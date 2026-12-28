/* mse_ed2k.h - eD2k and Kad engine, built from the source code of aMule.
 *
 * This library contains aMule, so the whole library is under the GNU GPL, version 2 or later.
 *
 * The engine runs in its own thread of the calling process. No program is started and no
 * control port is opened. Every function can be called from any thread, except from a callback.
 * The strings given to a callback are UTF-8 and are only valid during the call.
 */
#ifndef MSE_ED2K_H
#define MSE_ED2K_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MSE_ED2K_API __attribute__((visibility("default")))

/* Starts the engine with the preferences of `directory`/amule.conf. Waits until it is ready.
 * It can only be started once in a process. Returns 0, or -1 with a text in `error`. */
MSE_ED2K_API int mse_ed2k_start(const char* directory, char* error, size_t error_size);
/* Saves everything and ends the engine. It cannot be started again. */
MSE_ED2K_API void mse_ed2k_stop(void);
MSE_ED2K_API int mse_ed2k_is_running(void);
MSE_ED2K_API const char* mse_ed2k_version(void);

/* The functions below return -1 when the engine does not run or does not answer. */

struct mse_ed2k_status
{
    int ed2k_connected;
    int ed2k_connecting;
    int low_id; /* The other clients cannot open a connection to this computer. */
    int kad_running;
    int kad_connected;
    int kad_firewalled;
    unsigned servers;
    unsigned kad_users;
    double download_rate; /* Bytes per second. */
    double upload_rate;
    char server[128];
    uint64_t received; /* Bytes of the files since the start. */
    uint64_t sent;
};
MSE_ED2K_API int mse_ed2k_get_status(struct mse_ed2k_status* status);
/* Enables or disables the networks, and connects to the enabled ones. */
MSE_ED2K_API int mse_ed2k_set_networks(int ed2k, int kad);
/* Limits in KiB per second. 0 for no limit. */
MSE_ED2K_API int mse_ed2k_set_limits(unsigned download, unsigned upload);
/* Adds a server. Returns 1 when it is new, 0 when it was known. */
MSE_ED2K_API int mse_ed2k_add_server(const char* address, uint16_t port, const char* name);

enum mse_ed2k_scope { MSE_ED2K_LOCAL = 0, MSE_ED2K_GLOBAL = 1, MSE_ED2K_KAD = 2, MSE_ED2K_ALL = 5 };

struct mse_ed2k_query
{
    const char* text;
    const char* type;      /* "", "Audio", "Video", "Image", "Pro", "Doc", "Arc" or "Iso". */
    const char* extension; /* Without the dot, or "". */
    uint64_t min_size;
    uint64_t max_size;
    uint32_t min_sources;
    enum mse_ed2k_scope scope;
};
/* Starts a search. Gives its number in `id`. */
MSE_ED2K_API int mse_ed2k_search(const struct mse_ed2k_query* query, uint32_t* id, char* error, size_t error_size);

struct mse_ed2k_file
{
    const char* name;
    const char* hash; /* 32 hexadecimal digits. */
    uint64_t size;
    uint32_t sources;
    uint32_t complete_sources;
};
typedef void (*mse_ed2k_file_callback)(const struct mse_ed2k_file* file, void* context);
/* Lists the results found until now. Returns 1 while the search runs, 0 when it is finished. */
MSE_ED2K_API int mse_ed2k_results(uint32_t id, mse_ed2k_file_callback callback, void* context);
/* Asks more computers of the Kad network. Returns 1 when it can be repeated later. */
MSE_ED2K_API int mse_ed2k_more_results(uint32_t id);
/* Ends a search and forgets its results. */
MSE_ED2K_API int mse_ed2k_close_search(uint32_t id);

enum mse_ed2k_state
{
    MSE_ED2K_WAITING,
    MSE_ED2K_DOWNLOADING,
    MSE_ED2K_PAUSED,
    MSE_ED2K_CHECKING,
    MSE_ED2K_COMPLETING,
    MSE_ED2K_COMPLETE,
    MSE_ED2K_ERROR,
    MSE_ED2K_DISK_FULL
};
struct mse_ed2k_transfer
{
    const char* name;
    const char* hash;
    uint64_t size;
    uint64_t done;
    double rate; /* Bytes per second. */
    uint32_t sources;
    uint32_t active_sources;
    enum mse_ed2k_state state;
};
typedef void (*mse_ed2k_transfer_callback)(const struct mse_ed2k_transfer* transfer, void* context);
MSE_ED2K_API int mse_ed2k_transfers(mse_ed2k_transfer_callback callback, void* context);
/* Adds an ed2k:// link. Returns 1 when it was accepted, 0 when it was refused. */
MSE_ED2K_API int mse_ed2k_add_link(const char* link);
/* Return 1 when the transfer exists, otherwise 0. */
MSE_ED2K_API int mse_ed2k_pause(const char* hash);
MSE_ED2K_API int mse_ed2k_resume(const char* hash);
/* Cancels an unfinished download and deletes its data, or forgets a finished one. */
MSE_ED2K_API int mse_ed2k_remove(const char* hash);

#ifdef __cplusplus
}
#endif
#endif
