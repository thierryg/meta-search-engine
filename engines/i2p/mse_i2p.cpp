/* mse_i2p.cpp - Runs the libraries of i2pd, like its daemon does, without its command line. */
#include "mse_i2p.h"

#include "ClientContext.h"
#include "Config.h"
#include "Crypto.h"
#include "FS.h"
#include "I18N.h"
#include "Log.h"
#include "NetDb.hpp"
#include "RouterContext.h"
#include "Transports.h"
#include "Tunnel.h"
#include "version.h"

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <pthread.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::mutex g_mutex;
bool g_started = false;
bool g_running = false;

void launch(const std::string& directory, const std::string& certificates, const std::string& choices, int port)
{
    std::vector<std::string> options{
        "i2pd", "--datadir=" + directory, "--certsdir=" + certificates,
        "--loglevel=warn",
        // Only the proxy: no console, no other service on this computer, no port on the router.
        "--httpproxy.enabled=true", "--httpproxy.address=127.0.0.1", "--httpproxy.port=" + std::to_string(port),
        "--socksproxy.enabled=false", "--sam.enabled=false", "--bob.enabled=false", "--i2cp.enabled=false",
        "--http.enabled=false", "--i2pcontrol.enabled=false", "--upnp.enabled=false",
        // The first list of computers must be signed.
        "--reseed.verify=true"};
    std::istringstream lines(choices);
    for (std::string line; std::getline(lines, line);) {
        const auto equal = line.find('=');
        const std::string name = line.substr(0, equal);
        // The switches have no value.
        if (name == "notransit" || name == "ipv6") {
            if (line.substr(equal + 1) == "true") {
                options.push_back("--" + name);
            }
        } else if (!line.empty()) {
            options.push_back("--" + line);
        }
    }
    std::vector<char*> arguments;
    for (auto& option : options) {
        arguments.push_back(option.data());
    }
    i2p::config::Init();
    i2p::config::ParseCmdline(int(arguments.size()), arguments.data(), true);
    i2p::config::Finalize();
    i2p::fs::SetAppName("i2pd");
    i2p::fs::DetectDataDir(directory, false);
    i2p::fs::Init();
    i2p::fs::SetCertsDir(certificates);
    i2p::log::Logger().SetLogLevel("warn");
    i2p::log::Logger().SendTo(i2p::fs::DataDirPath("log"));
    i2p::i18n::SetLanguage("english"); // The error pages of the proxy need one.
    i2p::crypto::InitCrypto(false);
    i2p::transport::InitAddressFromIface();
    int network = 0;
    i2p::config::GetOption("netid", network);
    i2p::context.SetNetID(network);
    i2p::transport::transports.SetCheckReserved(true);
    i2p::context.Init();
    i2p::transport::InitTransports();
    i2p::context.SetFloodfill(false);
    bool alone = true, hidden = false, tcp = true, udp = true;
    std::string bandwidth;
    int share = 0;
    std::uint32_t tunnels = 0;
    i2p::config::GetOption("notransit", alone);
    i2p::config::GetOption("trust.hidden", hidden);
    i2p::config::GetOption("bandwidth", bandwidth);
    i2p::config::GetOption("share", share);
    i2p::config::GetOption("ntcp2.enabled", tcp);
    i2p::config::GetOption("ssu2.enabled", udp);
    i2p::config::GetOption("limits.transittunnels", tunnels);
    i2p::context.SetAcceptsTunnels(!alone);
    i2p::tunnel::tunnels.SetMaxNumTransitTunnels(tunnels);
    i2p::context.SetBandwidth(std::atoi(bandwidth.c_str()));
    i2p::context.SetShareRatio(share);
    i2p::context.SetHidden(hidden);

    i2p::log::Logger().Start();
    i2p::data::netdb.Start();
    i2p::transport::transports.Start(tcp, udp);
    if (!i2p::transport::transports.IsBoundSSU2() && !i2p::transport::transports.IsBoundNTCP2()) {
        i2p::transport::transports.Stop();
        i2p::data::netdb.Stop();
        throw std::runtime_error("no port can be opened");
    }
    i2p::tunnel::tunnels.Start();
    i2p::context.Start();
    i2p::client::context.Start();
}

} // namespace

int mse_i2p_start(const char* directory, const char* certificates, const char* options, int proxy_port, char* error, int error_size)
{
    const std::lock_guard lock(g_mutex);
    if (g_started) {
        std::snprintf(error, size_t(error_size), "%s", "it was already started");
        return -1;
    }
    g_started = true;
    // The signals of the process are for the application. The new threads inherit this mask.
    sigset_t all, previous;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, &previous);
    int result = 0;
    try {
        launch(directory, certificates, options, proxy_port);
        g_running = true;
    } catch (const std::exception& problem) {
        std::snprintf(error, size_t(error_size), "%s", problem.what());
        result = -1;
    }
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    return result;
}

void mse_i2p_get_status(mse_i2p_status* status)
{
    const std::lock_guard lock(g_mutex);
    *status = {};
    if (g_running) {
        status->running = 1;
        status->routers = i2p::data::netdb.GetNumRouters();
        status->inbound = int(i2p::tunnel::tunnels.CountInboundTunnels());
        status->outbound = int(i2p::tunnel::tunnels.CountOutboundTunnels());
        if (const auto proxy = i2p::client::context.GetHttpProxy()) {
            const auto destination = proxy->GetLocalDestination();
            status->ready = destination && destination->IsReady();
        }
        status->received = i2p::transport::transports.GetTotalReceivedBytes();
        status->sent = i2p::transport::transports.GetTotalSentBytes();
    }
}

void mse_i2p_stop(void)
{
    const std::lock_guard lock(g_mutex);
    if (!g_running) {
        return;
    }
    g_running = false;
    i2p::client::context.Stop();
    i2p::context.Stop();
    i2p::tunnel::tunnels.Stop();
    i2p::transport::transports.Stop();
    i2p::data::netdb.Stop();
    i2p::crypto::TerminateCrypto();
    i2p::log::Logger().Stop();
}

const char* mse_i2p_version(void)
{
    return VERSION;
}
