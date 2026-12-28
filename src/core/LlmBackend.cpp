#include "core/LocalModels.h"

#ifdef MSE_WITH_LLM
#include <mse_llm.h>
#endif

namespace mse {

#ifdef MSE_WITH_LLM
namespace {

constexpr int kContext = 8192; ///< Tokens: the instructions, a list of results and the answer.

class LlamaBackend final : public LlmBackend
{
public:
    Status load(const QString& path, int threads) override
    {
        unload();
        char error[256] = "";
        m_model.reset(mse_llm_load(path.toUtf8().constData(), kContext, threads, error, sizeof error));
        return m_model ? Status{} : fail(ErrorCode::Unavailable, QString::fromUtf8(error));
    }
    void unload() override { m_model.reset(); }
    Result<QString> generate(const QString& system, const QString& user, const QString& grammar, int maxTokens, const std::stop_token& stop) override
    {
        if (!m_model) {
            return fail(ErrorCode::Unavailable, QStringLiteral("No language model is loaded"));
        }
        const std::stop_callback interrupt(stop, [this] { mse_llm_stop(m_model.get()); });
        QByteArray answer;
        const auto receive = [](const char* data, size_t size, void* target) { static_cast<QByteArray*>(target)->append(data, qsizetype(size)); };
        const QByteArray rules = grammar.toUtf8();
        char error[256] = "";
        const int result = mse_llm_generate(m_model.get(), system.toUtf8().constData(), user.toUtf8().constData(), rules.isEmpty() ? nullptr : rules.constData(),
                                            maxTokens, receive, &answer, error, sizeof error);
        if (result == 2) {
            return fail(ErrorCode::Cancelled, QStringLiteral("The question was cancelled"));
        }
        return result < 0 ? Result<QString>(fail(ErrorCode::Unavailable, QString::fromUtf8(error))) : QString::fromUtf8(answer);
    }

private:
    std::unique_ptr<mse_llm, decltype(&mse_llm_free)> m_model{nullptr, mse_llm_free};
};

} // namespace

std::unique_ptr<LlmBackend> createLlmBackend()
{
    return std::make_unique<LlamaBackend>();
}
#else
std::unique_ptr<LlmBackend> createLlmBackend()
{
    return nullptr;
}
#endif

} // namespace mse
