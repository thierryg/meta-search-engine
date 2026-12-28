// Bridge between the C interface of mse-llm and llama.cpp.
#include "mse_llm.h"

#include <llama.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct mse_llm
{
    std::unique_ptr<llama_model, decltype(&llama_model_free)> model{nullptr, llama_model_free};
    std::unique_ptr<llama_context, decltype(&llama_free)> context{nullptr, llama_free};
    std::string chat_template;
    std::vector<llama_token> memory; ///< Tokens that the context has already read.
    std::atomic<bool> stop{false};
};

namespace {

void report(char* error, size_t size, const char* text)
{
    if (error && size > 0) {
        std::snprintf(error, size, "%s", text);
    }
}

/// Text of the conversation in the format of the model. Empty when the format is unknown.
std::string conversation(const mse_llm& llm, const char* system, const char* user)
{
    const llama_chat_message messages[]{{"system", system}, {"user", user}};
    const char* format = llm.chat_template.empty() ? "chatml" : llm.chat_template.c_str();
    const int size = llama_chat_apply_template(format, messages, 2, true, nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::string text(size_t(size) + 1, '\0');
    llama_chat_apply_template(format, messages, 2, true, text.data(), int(text.size()));
    text.resize(size_t(size));
    if (llm.chat_template.find("<think>") != std::string::npos) {
        text += "<think>\n\n</think>\n\n"; // The answer is a short form: the model must not reason first.
    }
    return text;
}

int generate(mse_llm& llm, const char* system, const char* user, const char* grammar, int max_tokens, mse_llm_receiver receiver,
             void* data, char* error, size_t error_size)
{
    llama_context* context = llm.context.get();
    const llama_vocab* vocabulary = llama_model_get_vocab(llm.model.get());
    const std::string prompt = conversation(llm, system, user);
    if (prompt.empty()) {
        report(error, error_size, "The conversation format of this model is not supported");
        return -1;
    }
    std::vector<llama_token> tokens(prompt.size() + 8);
    const int count = llama_tokenize(vocabulary, prompt.data(), int(prompt.size()), tokens.data(), int(tokens.size()), true, true);
    if (count <= 0 || count + max_tokens > int(llama_n_ctx(context))) {
        report(error, error_size, "The request is too long for this model");
        return -1;
    }
    tokens.resize(size_t(count));

    const std::unique_ptr<llama_sampler, decltype(&llama_sampler_free)> answer(llama_sampler_init_greedy(), llama_sampler_free);
    std::unique_ptr<llama_sampler, decltype(&llama_sampler_free)> rules(nullptr, llama_sampler_free);
    if (grammar) {
        rules.reset(llama_sampler_init_grammar(vocabulary, grammar, "root"));
        if (!rules) {
            report(error, error_size, "Invalid grammar");
            return -1;
        }
    }
    const std::unique_ptr<llama_batch_ext, decltype(&llama_batch_ext_free)> batch(llama_batch_ext_init(context), llama_batch_ext_free);

    // The instructions are the same for every question: the context keeps their common beginning.
    auto* memory = llama_get_memory(context);
    int known = 0;
    while (known < count - 1 && known < int(llm.memory.size()) && llm.memory[size_t(known)] == tokens[size_t(known)]) {
        ++known;
    }
    if (known > 0 && !llama_memory_seq_rm(memory, 0, known, -1)) { // Some models cannot go back.
        known = 0;
    }
    if (known == 0) {
        llama_memory_clear(memory, true);
    }
    llm.memory.clear(); // Until the end of the reading, which can fail.

    llama_pos position = known;
    // The end of the prompt gives the first token of the answer, so only this position has an output.
    const auto process = [&](const llama_token* first, int size, bool last) {
        llama_batch_ext_clear(batch.get());
        for (int i = 0; i < size; ++i) {
            const int index = llama_batch_ext_add_token(batch.get(), 0, first[i]);
            if (index < 0 || !llama_batch_ext_set_pos(batch.get(), index, &position)) {
                return -1;
            }
            ++position;
            llama_batch_ext_set_output_logits(batch.get(), index, last && i == size - 1);
        }
        return llama_process(context, LLAMA_PROCESS_TYPE_DECODE, batch.get());
    };
    const int step = int(llama_n_batch(context));
    for (int done = known; done < count; done += step) {
        const int size = std::min(step, count - done);
        const int result = process(tokens.data() + done, size, done + size == count);
        if (llm.stop) {
            return 2;
        }
        if (result != 0) {
            report(error, error_size, "The model could not read the request");
            return -1;
        }
    }

    llm.memory = tokens;

    const int size = llama_vocab_n_tokens(vocabulary);
    std::vector<llama_token_data> candidates(static_cast<size_t>(size));
    for (int produced = 0; produced < max_tokens; ++produced) {
        const float* logits = llama_get_logits_ith(context, -1);
        const auto fill = [&] {
            for (int i = 0; i < size; ++i) {
                candidates[size_t(i)] = {i, logits[i], 0.0F};
            }
            return llama_token_data_array{candidates.data(), candidates.size(), -1, false};
        };
        // Greedy: the same question gives the same answer. The grammar is slow on a whole
        // vocabulary, so it first verifies the preferred token only.
        llama_token token = llama_token(std::max_element(logits, logits + size) - logits);
        if (rules) {
            llama_token_data only{token, 0.0F, 0.0F};
            llama_token_data_array single{&only, 1, -1, false};
            llama_sampler_apply(rules.get(), &single);
            if (only.logit < -1e30F) {
                auto all = fill();
                llama_sampler_apply(rules.get(), &all);
                llama_sampler_apply(answer.get(), &all);
                token = all.data[all.selected].id;
            }
            llama_sampler_accept(rules.get(), token);
        }
        if (llama_vocab_is_eog(vocabulary, token)) {
            return 0;
        }
        char piece[256];
        const int length = llama_token_to_piece(vocabulary, token, piece, sizeof piece, 0, false);
        if (length > 0) {
            receiver(piece, size_t(length), data);
        }
        const int result = process(&token, 1, true);
        if (llm.stop) {
            return 2;
        }
        if (result != 0) {
            report(error, error_size, "The model stopped before the end of its answer");
            return -1;
        }
        llm.memory.push_back(token);
    }
    return 1;
}

} // namespace

mse_llm* mse_llm_load(const char* path, int context, int threads, char* error, size_t error_size)
{
    static std::once_flag once;
    std::call_once(once, [] {
        llama_log_set([](ggml_log_level, const char*, void*) {}, nullptr);
        llama_backend_init();
    });
    try {
        auto llm = std::make_unique<mse_llm>();
        llm->model.reset(llama_model_load_from_file(path, llama_model_default_params()));
        if (!llm->model) {
            report(error, error_size, "This model file cannot be loaded");
            return nullptr;
        }
        if (const char* format = llama_model_chat_template(llm->model.get(), nullptr)) {
            llm->chat_template = format;
        }
        llama_context_params parameters = llama_context_default_params();
        parameters.n_ctx = uint32_t(context);
        parameters.n_batch = 512;
        // Half of the logical processors is close to the number of real cores.
        const int automatic = std::max(1, int(std::thread::hardware_concurrency()) / 2);
        parameters.n_threads = parameters.n_threads_batch = threads > 0 ? threads : automatic;
        parameters.abort_callback = [](void* data) { return static_cast<mse_llm*>(data)->stop.load(); };
        parameters.abort_callback_data = llm.get();
        llm->context.reset(llama_init_from_model(llm->model.get(), parameters));
        if (!llm->context) {
            report(error, error_size, "Not enough memory for this model");
            return nullptr;
        }
        return llm.release();
    } catch (const std::exception& failure) {
        report(error, error_size, failure.what());
        return nullptr;
    }
}

void mse_llm_free(mse_llm* model)
{
    delete model;
}

int mse_llm_generate(mse_llm* model, const char* system, const char* user, const char* grammar, int max_tokens,
                     mse_llm_receiver receiver, void* receiver_data, char* error, size_t error_size)
{
    int result = -1;
    try {
        result = generate(*model, system, user, grammar, max_tokens, receiver, receiver_data, error, error_size);
    } catch (const std::exception& failure) { // A C interface cannot throw.
        report(error, error_size, failure.what());
    }
    if (result == 2 || result < 0) {
        model->memory.clear(); // The interrupted reading left the context in an unknown state.
    }
    model->stop = false;
    return result;
}

void mse_llm_stop(mse_llm* model)
{
    model->stop = true;
}
