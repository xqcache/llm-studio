#include "Console.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace Cli {
namespace {
int terminalColumns() {
#ifdef Q_OS_WIN
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info))
        return info.srWindow.Right - info.srWindow.Left + 1;
#else
    winsize size{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col)
        return size.ws_col;
#endif
    return qEnvironmentVariableIntValue("COLUMNS");
}

} // namespace

// Estimate terminal cells per grapheme. Keep combining marks and emoji sequences
// with their base character, and treat ambiguous-width characters as narrow.
int cells(QStringView cluster) {
    const auto first = cluster.front();
    const char32_t c = first.isHighSurrogate() && cluster.size() > 1
        ? QChar::surrogateToUcs4(first, cluster[1]) : first.unicode();
    if (c < 0x80 && cluster.size() == 1) return 1;
    const auto category = QChar::category(c);
    if (category == QChar::Mark_NonSpacing || category == QChar::Other_Format) return 0;
    const bool wide = (c >= 0x1100 && c <= 0x115f) || c == 0x2329 || c == 0x232a ||
        (c >= 0x2e80 && c <= 0xa4cf && c != 0x303f) || (c >= 0xac00 && c <= 0xd7a3) ||
        (c >= 0xf900 && c <= 0xfaff) || (c >= 0xfe10 && c <= 0xfe19) ||
        (c >= 0xfe30 && c <= 0xfe6f) || (c >= 0xff01 && c <= 0xff60) ||
        (c >= 0xffe0 && c <= 0xffe6) || (c >= 0x1f300 && c <= 0x1faff) ||
        (c >= 0x20000 && c <= 0x3fffd) || cluster.contains(QChar(0xfe0f));
    return wide ? 2 : 1;
}

namespace {
struct Line {
    QString text;
    int width = 0;
};

QList<Line> wrap(const QString &text, int limit = 0) {
    QList<Line> lines;
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, text);
    int width = 0;
    qsizetype start = 0, pos = 0;
    for (auto end = graphemes.toNextBoundary(); end >= 0; end = graphemes.toNextBoundary()) {
        const int n = cells(QStringView(text).sliced(pos, end - pos));
        if (limit && width + n > limit) {
            lines.append({text.mid(start, pos - start), width});
            start = pos;
            width = 0;
        }
        width += n;
        pos = end;
    }
    lines.append({text.mid(start), width});
    return lines;
}
} // namespace

void table(const List &rows, const QStringList &keys) {
    if (json) return send(stdout, encode({{"items", rows}}));
    static const QSet<QString> numeric{"size", "downloads", "bytes", "done", "total",
                                       "speed", "port", "context"};
    static const QRegularExpression controls("[\\x00-\\x1f\\x7f-\\x9f\\x{2028}\\x{2029}]");
    const int count = int(keys.size());
    QList<int> widths(count, 0);
    QList<QList<Line>> data;
    auto add = [&](const Map *row) {
        QList<Line> fields;
        for (int i = 0; i < count; ++i) {
            auto field = row ? row->value(keys[i]).toString() : keys[i];
            field.remove(controls);
            fields << wrap(field.isEmpty() ? "-" : field).first();
            widths[i] = qMax(widths[i], fields.last().width);
        }
        data << fields;
    };
    add(nullptr);
    for (const auto &item : rows) {
        const auto row = item.toMap();
        add(&row);
    }

    // Fit long names to the terminal without losing any part of a repository ID.
    const int columns = terminalColumns();
    int total = bordered ? 3 * count + 1 : 2 * (count - 1);
    for (int width : widths) total += width;
    while (columns > 0 && total > columns) {
        int widest = -1;
        for (int i = 0; i < count; ++i)
            if (!numeric.contains(keys[i]) && widths[i] > qMax(4, data.first()[i].width) &&
                (widest < 0 || widths[i] > widths[widest])) widest = i;
        if (widest < 0) break;
        --widths[widest];
        --total;
    }

    QString border = "+";
    if (bordered)
        for (int width : widths) border += QString(width + 2, '-') + '+';
    QStringList output;
    if (bordered) output << border;
    for (int r = 0; r < data.size(); ++r) {
        const auto &row = data.at(r);
        QList<QList<Line>> parts;
        qsizetype height = 1;
        for (int i = 0; i < count; ++i) {
            parts << (row[i].width > widths[i] ? wrap(row[i].text, widths[i]) : QList<Line>{row[i]});
            height = qMax(height, parts.last().size());
        }
        for (qsizetype j = 0; j < height; ++j) {
            QString line = bordered ? "| " : "";
            int end = count;
            if (!bordered) while (end > 0 && parts.at(end - 1).size() <= j) --end;
            for (int i = 0; i < end; ++i) {
                if (i) line += bordered ? " | " : "  ";
                const auto part = parts.at(i).value(j);
                const bool right = numeric.contains(keys[i]);
                const bool padded = right || bordered || i + 1 < end;
                const QString pad(padded ? widths[i] - part.width : 0, ' ');
                line += right ? pad + part.text : part.text + pad;
            }
            if (bordered) line += " |";
            output << line;
        }
        if (bordered && r == 0) output << border;
    }
    if (bordered && !rows.isEmpty()) output << border;
    send(stdout, output.join('\n').toUtf8() + '\n');
}

void print(const Map &result, const QString &text) {
    if (json) return send(stdout, encode(result));
    if (!bordered) return send(stdout, text.toUtf8() + '\n');

    // Single-record commands use a two-column table, including nested values.
    List rows;
    for (auto it = result.cbegin(); it != result.cend(); ++it) {
        const auto doc = QJsonDocument::fromVariant(it.value());
        auto value = doc.isNull() ? it.value().toString() : QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
        value.replace('\n', "\\n").replace('\t', "\\t");
        rows << Map{{"field", it.key()}, {"value", value}};
    }
    table(rows, {"field", "value"});
}
} // namespace Cli
