/* C interface of the library mse-llm: one language model of llama.cpp in memory. The functions are
 * blocking. Only mse_llm_stop() can be called from another thread than the one that works. */
#ifndef MSE_LLM_H
#define MSE_LLM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MSE_LLM_API __attribute__((visibility("default")))

typedef struct mse_llm mse_llm;

/* Loads a GGUF file. `context` is a number of tokens; `threads` is 0 for an automatic choice.
 * Returns NULL and an English message after a failure. */
MSE_LLM_API mse_llm* mse_llm_load(const char* path, int context, int threads, char* error, size_t error_size);
MSE_LLM_API void mse_llm_free(mse_llm* model);

/* Receives the answer, piece by piece. A piece can end in the middle of a UTF-8 character. */
typedef void (*mse_llm_receiver)(const char* data, size_t size, void* user);

/* Answers one request, without memory of the previous ones. `grammar` is a GBNF grammar whose root
 * rule is "root", or NULL. Returns 0 at the end of the answer, 1 when `max_tokens` is reached,
 * 2 after mse_llm_stop(), and -1 after a failure. */
MSE_LLM_API int mse_llm_generate(mse_llm* model, const char* system, const char* user, const char* grammar, int max_tokens,
                                 mse_llm_receiver receiver, void* receiver_data, char* error, size_t error_size);
/* Interrupts the current answer. The next one starts normally. */
MSE_LLM_API void mse_llm_stop(mse_llm* model);

#ifdef __cplusplus
}
#endif

#endif
