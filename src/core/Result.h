/// @file Result.h
/// Error handling vocabulary shared by every module.
#pragma once

#include <QString>

#include <expected>
#include <utility>

namespace mse {

/// Broad failure families, so callers can react without parsing messages.
enum class ErrorCode {
    InvalidArgument, ///< The caller or the user supplied an unacceptable value.
    NotFound,        ///< A file, record or program does not exist.
    Io,              ///< A file system or database operation failed.
    Network,         ///< The connection failed or the server answered with an error.
    Timeout,         ///< The operation did not finish in time.
    Cancelled,       ///< The user stopped the operation.
    Blocked,         ///< A security rule refused the operation.
    Auth,            ///< The credentials are missing or were refused.
    Format,          ///< Input data is malformed or unsupported.
    Certificate,     ///< The identity of a server cannot be verified.
    Unavailable,     ///< A service or a program is not available.
};

/// Failure description. `message` is suitable for end users.
struct Error
{
    ErrorCode code{ErrorCode::InvalidArgument};
    QString message;
};

/// Value of type T, or an Error. The project does not throw for expected failures.
template <typename T> using Result = std::expected<T, Error>;

/// Outcome of an operation that yields no value.
using Status = Result<void>;

/// Builds the error alternative of a Result.
[[nodiscard]] inline std::unexpected<Error> fail(ErrorCode code, QString message)
{
    return std::unexpected(Error{code, std::move(message)});
}

} // namespace mse
