#pragma once
#include "Console.h"

namespace Cli {
// Keep stdout available for the result. Redirected logs get occasional full lines.
class DownloadProgress {
    QElapsedTimer last;
    QString previous;
    const bool live = terminal(stderr);
    int width = 0;

  public:
    ~DownloadProgress() { finish(); }

    void finish() {
        if (width) send(stderr, "\n");
        width = 0;
        previous.clear();
        last.invalidate();
    }

    void update(qint64 done, qint64 total, double speed) {
        if (json) return;
        const bool complete = total > 0 && done >= total;
        if (!complete && last.isValid() && last.elapsed() < (live ? 150 : 2000)) return;
        auto size = [](qint64 bytes) { return QLocale::c().formattedDataSize(bytes, 1); };
        QString line = tr("Download ", "下载 ");
        if (total > 0) {
            const int percent = complete ? 100 : int(100.0 * done / total);
            const int bars = percent * 14 / 100;
            line += "[" + QString(bars, '#') + QString(14 - bars, '-') + "] "
                  + QString::number(percent).rightJustified(3) + "%  ";
        }
        line += size(done);
        if (total > 0) line += " / " + size(total);
        if (speed > 0) {
            line += "  " + size(qRound64(speed)) + "/s";
            if (!complete && total > 0) {
                const auto rate = qMax<qint64>(1, qRound64(speed));
                const auto seconds = 1 + (total - done - 1) / rate;
                line += tr("  ETA ", "  剩余 ") + QString::number(seconds / 60)
                      + ":" + QString::number(seconds % 60).rightJustified(2, '0');
            }
        }
        if (previous == line) return;
        previous = line;
        if (live) {
            // Chinese labels take two cells per character.
            const int cells = line.size() + (chinese ? (line.contains("剩余") ? 4 : 2) : 0);
            send(stderr, ("\r" + line + QString(qMax(0, width - cells), ' ')).toUtf8());
            width = cells;
        } else send(stderr, line.toUtf8() + '\n');
        last.start();
    }
};
} // namespace Cli
