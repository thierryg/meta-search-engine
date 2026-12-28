// bridge.cpp - Connects the C interface of mse_ed2k.h to the core of aMule.
//
// This file is compiled with aMule and is distributed under the same license: the GNU GPL,
// version 2 or later.
//
// aMule is not thread-safe: its objects belong to the thread that runs its event loop. Each
// function therefore sends a task to this thread and waits for its end.

#include "mse_ed2k.h"

#include "amule.h"
#include "DownloadQueue.h"
#include "PartFile.h"
#include "Preferences.h"
#include "SearchFile.h"
#include "SearchList.h"
#include "Server.h"
#include "ServerConnect.h"
#include "ServerList.h"
#include "Statistics.h"
#include "config.h"

#include <wx/app.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>

namespace {

enum class State { New, Starting, Running, Stopping, Stopped };

std::mutex g_mutex; // Protects g_state and the calls to CallAfter().
std::condition_variable g_changed;
State g_state = State::New;

void setState(State state)
{
	{
		const std::lock_guard<std::mutex> lock(g_mutex);
		g_state = state;
	}
	g_changed.notify_all();
}

void copyText(char *target, size_t size, const std::string &text)
{
	if (target && size) {
		std::snprintf(target, size, "%s", text.c_str());
	}
}

// Runs a task in the thread of aMule. Returns `failure` when this is not possible.
template <typename Function> int inEngine(Function task, int failure = -1)
{
	auto job = std::make_shared<std::packaged_task<int()>>(std::move(task));
	auto done = job->get_future();
	{
		const std::lock_guard<std::mutex> lock(g_mutex);
		if (g_state != State::Running) {
			return failure;
		}
		theApp->CallAfter([job] { (*job)(); });
	}
	// The end of the engine destroys the waiting tasks, which breaks their promise.
	try {
		return done.get();
	} catch (const std::exception &) {
		return failure;
	}
}

CPartFile *findTransfer(const std::string &hash)
{
	CMD4Hash id;
	return id.Decode(hash) ? theApp->downloadqueue->GetFileByID(id) : nullptr;
}

mse_ed2k_state stateOf(const CPartFile &file)
{
	switch (file.GetStatus()) {
	case PS_COMPLETE:
		return MSE_ED2K_COMPLETE;
	case PS_COMPLETING:
		return MSE_ED2K_COMPLETING;
	case PS_HASHING:
	case PS_WAITING_FOR_HASH:
	case PS_ALLOCATING:
		return MSE_ED2K_CHECKING;
	case PS_ERROR:
		return MSE_ED2K_ERROR;
	case PS_INSUFFICIENT:
		return MSE_ED2K_DISK_FULL;
	case PS_PAUSED:
		return MSE_ED2K_PAUSED;
	default:
		return file.IsStopped() ? MSE_ED2K_PAUSED
		       : file.GetTransferingSrcCount() ? MSE_ED2K_DOWNLOADING
						       : MSE_ED2K_WAITING;
	}
}

} // namespace

// Called by the modified aMule, in its own thread.
void MseEngineReady()
{
	setState(State::Running);
}

// Called after everything was saved. aMule ends its process here, because the destruction of
// wxWidgets is not reliable after a use of the network. This thread sleeps instead.
[[noreturn]] void MseEngineFinished()
{
	setState(State::Stopped);
	for (;;) {
		std::this_thread::sleep_for(std::chrono::hours(1));
	}
}

int mse_ed2k_start(const char *directory, char *error, size_t error_size)
{
	{
		const std::lock_guard<std::mutex> lock(g_mutex);
		if (g_state == State::Running) {
			return 0;
		}
		if (g_state != State::New) {
			copyText(error, error_size, "The eD2k engine cannot be started twice");
			return -1;
		}
		g_state = State::Starting;
	}
	std::thread([config = std::string("--config-dir=") + directory] {
		// wxWidgets keeps these pointers.
		static std::string arguments[] = { "meta-search-engine", config, "--disable-fatal", "--enable-stdin" };
		static char *argv[] = { arguments[0].data(),
			arguments[1].data(),
			arguments[2].data(),
			arguments[3].data(),
			nullptr };
		int argc = 4;
		wxEntry(argc, argv);
		// Only reached when the start failed: a normal end stops in MseEngineFinished().
		setState(State::Stopped);
	}).detach();
	std::unique_lock<std::mutex> lock(g_mutex);
	g_changed.wait(lock, [] { return g_state != State::Starting; });
	if (g_state != State::Running) {
		copyText(error, error_size, "The eD2k engine did not start: see the file logfile in its folder");
		return -1;
	}
	return 0;
}

void mse_ed2k_stop(void)
{
	std::unique_lock<std::mutex> lock(g_mutex);
	if (g_state != State::Running) {
		return;
	}
	g_state = State::Stopping;
	theApp->CallAfter([] { theApp->ExitMainLoop(); });
	g_changed.wait_for(lock, std::chrono::seconds(30), [] { return g_state == State::Stopped; });
}

int mse_ed2k_is_running(void)
{
	const std::lock_guard<std::mutex> lock(g_mutex);
	return g_state == State::Running;
}

const char *mse_ed2k_version(void)
{
	return "aMule " VERSION;
}

int mse_ed2k_get_status(struct mse_ed2k_status *status)
{
	return inEngine([status] {
		*status = {};
		status->ed2k_connected = theApp->IsConnectedED2K();
		status->ed2k_connecting = theApp->serverconnect->IsConnecting();
		status->low_id = status->ed2k_connected && theApp->serverconnect->IsLowID();
		status->kad_running = theApp->IsKadRunning();
		status->kad_connected = theApp->IsConnectedKad();
		status->kad_firewalled = status->kad_connected && theApp->IsFirewalledKad();
		status->servers = static_cast<unsigned>(theApp->serverlist->GetServerCount());
		status->kad_users = status->kad_running ? theApp->GetKadUsers() : 0;
		status->download_rate = theStats::GetDownloadRate();
		status->upload_rate = theStats::GetUploadRate();
		status->received = theStats::GetSessionReceivedBytes();
		status->sent = theStats::GetSessionSentBytes();
		if (const CServer *server = theApp->serverconnect->GetCurrentServer()) {
			copyText(status->server, sizeof(status->server), server->GetListName().utf8_string());
		}
		return 0;
	});
}

int mse_ed2k_set_networks(int ed2k, int kad)
{
	return inEngine([ed2k, kad] {
		const bool hadEd2k = thePrefs::GetNetworkED2K();
		const bool hadKad = thePrefs::GetNetworkKademlia();
		thePrefs::SetNetworkED2K(ed2k != 0);
		thePrefs::SetNetworkKademlia(kad != 0);
		theApp->ApplyNetworkChange(hadEd2k, hadKad);
		if (ed2k && !theApp->IsConnectedED2K() && !theApp->serverconnect->IsConnecting() &&
			theApp->serverlist->GetServerCount()) {
			theApp->serverconnect->ConnectToAnyServer();
		}
		if (kad && !theApp->IsKadRunning()) {
			theApp->StartKad();
		}
		return 0;
	});
}

int mse_ed2k_set_limits(unsigned download, unsigned upload)
{
	return inEngine([download, upload] {
		thePrefs::SetMaxDownload(download);
		thePrefs::SetMaxUpload(upload);
		return 0;
	});
}

int mse_ed2k_add_server(const char *address, uint16_t port, const char *name)
{
	return inEngine([host = std::string(address), port, label = std::string(name)] {
		auto server = std::make_unique<CServer>(port, wxString::FromUTF8(host.c_str()));
		server->SetListName(wxString::FromUTF8(label.empty() ? host.c_str() : label.c_str()));
		if (!theApp->serverlist->AddServer(server.get())) {
			return 0;
		}
		server.release(); // Now owned by the list.
		return 1;
	});
}

int mse_ed2k_search(const struct mse_ed2k_query *query, uint32_t *id, char *error, size_t error_size)
{
	return inEngine([=] {
		CSearchList::CSearchParams params;
		params.searchString = wxString::FromUTF8(query->text);
		params.typeText = wxString::FromUTF8(query->type);
		params.extension = wxString::FromUTF8(query->extension);
		params.minSize = query->min_size;
		params.maxSize = query->max_size;
		params.availability = query->min_sources;
		uint32 number = theApp->searchlist->AllocateEd2kId();
		const wxString problem = theApp->searchlist->StartNewSearch(
			&number, static_cast<SearchType>(static_cast<int>(query->scope)), params);
		if (!problem.IsEmpty()) {
			copyText(error, error_size, problem.utf8_string());
			return -1;
		}
		*id = number;
		return 0;
	});
}

int mse_ed2k_results(uint32_t id, mse_ed2k_file_callback callback, void *context)
{
	return inEngine([=] {
		for (const CSearchFile *file : theApp->searchlist->GetSearchResults(id)) {
			const std::string name = file->GetFileName().GetPrintable().utf8_string();
			const std::string hash = file->GetFileHash().Encode().utf8_string();
			const mse_ed2k_file item{ name.c_str(),
				hash.c_str(),
				file->GetFileSize(),
				file->GetSourceCount(),
				file->GetCompleteSourceCount() };
			callback(&item, context);
		}
		return theApp->searchlist->GetSearchLifecycleStateById(id) == CSearchList::SEARCH_LIFECYCLE_RUNNING ? 1
														    : 0;
	});
}

int mse_ed2k_more_results(uint32_t id)
{
	return inEngine([id] { return theApp->searchlist->RequestMoreResults(id) ? 1 : 0; });
}

int mse_ed2k_close_search(uint32_t id)
{
	return inEngine([id] {
		theApp->searchlist->StopSearchById(id);
		theApp->searchlist->RemoveResults(id);
		return 0;
	});
}

int mse_ed2k_transfers(mse_ed2k_transfer_callback callback, void *context)
{
	return inEngine([=] {
		std::vector<CPartFile *> files;
		theApp->downloadqueue->CopyFileList(files, true);
		for (const CPartFile *file : files) {
			const std::string name = file->GetFileName().GetPrintable().utf8_string();
			const std::string hash = file->GetFileHash().Encode().utf8_string();
			const auto state = stateOf(*file);
			const mse_ed2k_transfer item{ name.c_str(),
				hash.c_str(),
				file->GetFileSize(),
				state == MSE_ED2K_COMPLETE ? file->GetFileSize() : file->GetCompletedSize(),
				file->GetKBpsDown() * 1024.0,
				file->GetSourceCount(),
				file->GetTransferingSrcCount(),
				state };
			callback(&item, context);
		}
		return 0;
	});
}

int mse_ed2k_add_link(const char *link)
{
	return inEngine([text = std::string(link)] {
		return theApp->downloadqueue->AddLink(wxString::FromUTF8(text.c_str())) ? 1 : 0;
	});
}

int mse_ed2k_pause(const char *hash)
{
	return inEngine([id = std::string(hash)] {
		CPartFile *file = findTransfer(id);
		if (file) {
			file->PauseFile();
		}
		return file ? 1 : 0;
	});
}

int mse_ed2k_resume(const char *hash)
{
	return inEngine([id = std::string(hash)] {
		CPartFile *file = findTransfer(id);
		if (file) {
			file->ResumeFile();
		}
		return file ? 1 : 0;
	});
}

int mse_ed2k_remove(const char *hash)
{
	return inEngine([id = std::string(hash)] {
		if (CPartFile *file = findTransfer(id)) {
			file->Delete();
			return 1;
		}
		// The finished downloads are in another list, without an index on the hash.
		std::vector<CPartFile *> files;
		theApp->downloadqueue->CopyFileList(files, true);
		for (CPartFile *file : files) {
			if (file->IsCompleted() && file->GetFileHash().Encode().utf8_string() == id) {
				theApp->downloadqueue->ClearCompleted({ file->ECID() });
				return 1;
			}
		}
		return 0;
	});
}
