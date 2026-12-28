/* mse_tor.c - Runs the embedding interface of Tor (tor_api.h) in a thread. */
#include "mse_tor.h"

#include "tor_api.h"

#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <string.h>

static atomic_int g_started = 0;
static atomic_int g_running = 0;
static pthread_t g_thread;
static char g_configuration[4096];

static void* run(void* data)
{
    tor_main_configuration_t* configuration = data;
    tor_run_main(configuration);
    tor_main_configuration_free(configuration);
    atomic_store(&g_running, 0);
    return NULL;
}

int mse_tor_start(const char* path)
{
    /* Tor keeps the pointers of its arguments. */
    static char* arguments[] = {"tor", "-f", g_configuration, "--quiet", NULL};
    if (strlen(path) >= sizeof(g_configuration) || atomic_exchange(&g_started, 1)) {
        return -1;
    }
    strcpy(g_configuration, path);
    tor_main_configuration_t* configuration = tor_main_configuration_new();
    if (!configuration) {
        return -1;
    }
    const int control = tor_main_configuration_setup_control_socket(configuration);
    if (control < 0 || tor_main_configuration_set_command_line(configuration, 4, arguments) < 0) {
        tor_main_configuration_free(configuration);
        return -1;
    }
    /* The signals of the process are for the application. */
    sigset_t all, previous;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, &previous);
    atomic_store(&g_running, 1);
    const int failed = pthread_create(&g_thread, NULL, run, configuration);
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    if (failed) {
        atomic_store(&g_running, 0);
        tor_main_configuration_free(configuration);
        return -1;
    }
    return control;
}

void mse_tor_join(void)
{
    if (atomic_load(&g_started)) {
        pthread_join(g_thread, NULL);
    }
}

int mse_tor_is_running(void)
{
    return atomic_load(&g_running);
}

const char* mse_tor_version(void)
{
    return tor_api_get_provider_version();
}
