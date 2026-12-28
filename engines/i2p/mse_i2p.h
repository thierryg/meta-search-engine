/* mse_i2p.h - I2P router (i2pd) that runs in threads of the calling process. */
#ifndef MSE_I2P_H
#define MSE_I2P_H

#ifdef __cplusplus
extern "C" {
#endif

#define MSE_I2P_API __attribute__((visibility("default")))

struct mse_i2p_status
{
    int running;
    int routers;                 /* Known computers of the network. */
    int inbound, outbound;       /* Tunnels of the router. */
    int ready;                   /* The proxy can reach the sites. */
    unsigned long long received; /* Bytes. */
    unsigned long long sent;
};

/* Starts the router, with its files in `directory` and an HTTP proxy for the sites .i2p on the
 * given port of 127.0.0.1. `options` contains lines "name=value" of i2pd. `certificates` contains the keys of the computers that give the first
 * addresses. Returns 0, or -1 with a text in `error`. Slow: some seconds.
 * It can only be started once in a process: i2pd does not join the network again after a stop. */
MSE_I2P_API int mse_i2p_start(const char* directory, const char* certificates, const char* options, int proxy_port, char* error, int error_size);
MSE_I2P_API void mse_i2p_get_status(struct mse_i2p_status* status);
/* Leaves the network. Slow. */
MSE_I2P_API void mse_i2p_stop(void);
MSE_I2P_API const char* mse_i2p_version(void);

#ifdef __cplusplus
}
#endif
#endif
