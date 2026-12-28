/* mse_tor.h - Tor client that runs in a thread of the calling process. */
#ifndef MSE_TOR_H
#define MSE_TOR_H

#ifdef __cplusplus
extern "C" {
#endif

#define MSE_TOR_API __attribute__((visibility("default")))

/* Starts Tor with a configuration file. Returns the socket of its control protocol, which is
 * already authenticated, or -1. Tor ends when this socket is closed.
 * It can only be started once in a process: use the option DisableNetwork to pause it. */
MSE_TOR_API int mse_tor_start(const char* configuration);
/* Waits for the end of Tor, after the socket was closed. */
MSE_TOR_API void mse_tor_join(void);
MSE_TOR_API int mse_tor_is_running(void);
MSE_TOR_API const char* mse_tor_version(void);

#ifdef __cplusplus
}
#endif
#endif
