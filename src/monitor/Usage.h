#pragma once
#include "core/Data.h"

namespace Usage {
QVariant realtime(const Data::Map &metrics, const Data::Map &previous, bool prefill);
QVariant average(const Data::Map &metrics, bool prefill);
Data::Map report(const Data::Map &hours, QDate today, int period, int offset);
} // namespace Usage
