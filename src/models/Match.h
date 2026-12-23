#pragma once
#include "core/Data.h"

namespace Match {
// Capacities are in GiB. Scores rank alternatives, they do not certify compatibility.
struct Device {
    double ram = 0, gpu = 0;
    int cuda = 0;
    bool unified = false, directories = false;
    double budget() const;
};
Device deviceFor(const Data::Map &resources = {});
Data::Map language(const Device &device, const Data::List &variants);
Data::Map picture(const Device &device, const Data::List &entries);
Data::Map tool(const Device &device, const Data::List &tools, const Data::Map &model,
               const QString &required, const QString &current, bool vision);
}
