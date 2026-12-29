/// @file LocalPort.h
/// Choice of the local ports of the engines.
#pragma once

#include <QtGlobal>

namespace mse {

/// A TCP port of 127.0.0.1 that nothing uses now: `preferred` when it is free, else one that the
/// system chooses. 0 when there is none.
[[nodiscard]] quint16 freeLocalPort(quint16 preferred = 0);

} // namespace mse
