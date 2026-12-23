#pragma once
#include "Match.h"
namespace MatchDetail {
inline constexpr double GiB = 1073741824.;
Data::Map unavailable(QString reason);
bool attachment(const QString &path);
int precision(const QString &text);
int fit(const Match::Device &d, double size, const QString &label);
QString estimate(const Match::Device &d, double size);
bool hasVision(const Data::Map &model);
}
