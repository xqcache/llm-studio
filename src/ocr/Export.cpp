#include "Documents.h"
#include <QFontMetricsF>
#include <QFontDatabase>
#include <QTextBlock>
#include <QTextCursor>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QTextDocument>

namespace {
QString normalizeTables(QString text) {
    // OTSL rows use cell tokens and <nl>. Keep the raw source untouched.
    static const QRegularExpression table(R"((?:<(?:fcel|ecel|lcel|ucel|xcel)>[^\n]*?<nl>\s*)+)");
    static const QRegularExpression cell(R"(<(?:fcel|ecel|lcel|ucel|xcel)>)");
    auto matches = table.globalMatch(text);
    QString out;
    qsizetype last = 0;
    while (matches.hasNext()) {
        auto m = matches.next();
        out += text.mid(last, m.capturedStart() - last) + "\n\n";
        bool first = true;
        for (auto row : m.captured().split("<nl>")) {
            if (row.trimmed().isEmpty())
                continue;
            auto cols = row.trimmed().split(cell);
            cols.removeFirst();
            out += "|" + cols.join("|") + "|\n";
            if (first)
                out += "|" + QString("---|").repeated(cols.size()) + "\n";
            first = false;
        }
        last = m.capturedEnd();
    }
    return out + text.mid(last);
}
// OCR layout markers are metadata, not HTML. Only unwrap a complete OCR envelope.
QString normalized(QString text) {
    static const QRegularExpression envelope(R"(^\s*<md>>?([\s\S]*)</md>\s*$)");
    const auto wrapped = envelope.match(text);
    if (wrapped.hasMatch())
        text = wrapped.captured(1);
    static const QRegularExpression marker(
        R"(<code>\s*(?:<loc_\d+>){4}\s*<_([\w+#. -]{1,48})_>)");
    auto matches = marker.globalMatch(text);
    QString out;
    qsizetype last = 0;
    while (matches.hasNext()) {
        const auto block = matches.next();
        if (block.capturedStart() < last)
            continue;
        out += normalizeTables(text.mid(last, block.capturedStart() - last));
        const auto start = block.capturedEnd();
        const auto next = matches.hasNext() ? matches.peekNext().capturedStart() : text.size();
        const auto offset = QStringView(text).mid(start, next - start).indexOf(u"</code>");
        auto end = offset < 0 ? next : start + offset;
        const bool closed = offset >= 0;
        auto code = text.mid(start, end - start);
        if (code.startsWith("\r\n")) code.remove(0, 2);
        else if (code.startsWith('\n')) code.remove(0, 1);
        auto language = block.captured(1).trimmed().toLower();
        if (language == "c++") language = "cpp";
        if (language == "c#") language = "csharp";
        // A literal Markdown fence inside source must not close our code block.
        qsizetype longest = 2, run = 0;
        for (auto c : std::as_const(code)) {
            run = c == QChar(96) ? run + 1 : 0;
            longest = qMax(longest, run);
        }
        const QString fence(longest + 1, QChar(96));
        if (!out.isEmpty()) out += "\n\n";
        out += fence + language + "\n" + code;
        if (!code.endsWith('\n')) out += '\n';
        out += fence + "\n\n";
        last = closed ? end + 7 : end;
    }
    return out + normalizeTables(text.mid(last));
}
class SafeDocument : public QTextDocument {
    QVariant loadResource(int, const QUrl &) override { return {}; }
};
QString formatted(const QString &text, bool plain = false) {
    SafeDocument doc;
    doc.setMarkdown(text, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) |
                                          QTextDocument::MarkdownNoHTML);
    if (plain)
        return doc.toPlainText();
    QTextCharFormat mono;
    mono.setFontFamilies({QFontDatabase::systemFont(QFontDatabase::FixedFont).family()});
    for (auto block = doc.begin(); block.isValid(); block = block.next()) {
        if (!block.blockFormat().hasProperty(QTextFormat::BlockCodeFence))
            continue;
        QTextCursor cursor(block);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(mono);
    }
    auto html = doc.toHtml();
    html.replace(QRegularExpression("<img\\b[^>]*>"), "[图片]");
    html.replace(QRegularExpression(R"( href="[^"]*")"), "");
    // Simple inline TeX; preserve unsupported commands verbatim.
    static const QRegularExpression formula(R"(<pre\b[^>]*>[\s\S]*?</pre>(*SKIP)(*F)|\${1,2}([^$<\n]+)\${1,2})");
    auto matches = formula.globalMatch(html);
    QString out;
    qsizetype pos = 0;
    while (matches.hasNext()) {
        auto m = matches.next();
        auto eq = m.captured(1);
        eq.replace(QRegularExpression(R"(\\frac\{([^{}]*)\}\{([^{}]*)\})"), "<sup>\\1</sup>⁄<sub>\\2</sub>");
        eq.replace(QRegularExpression(R"(\\sqrt\{([^{}]*)\})"), "√(\\1)");
        eq.replace(QRegularExpression(R"(\^\{?([a-zA-Z0-9+-]+)\}?)"), "<sup>\\1</sup>");
        eq.replace(QRegularExpression(R"(_\{?([a-zA-Z0-9+-]+)\}?)"), "<sub>\\1</sub>");
        eq.replace("\\times", "×").replace("\\pi", "π").replace("\\leq", "≤").replace("\\geq", "≥");
        out += html.mid(pos, m.capturedStart() - pos) + "<i>" + eq + "</i>";
        pos = m.capturedEnd();
    }
    return out + html.mid(pos);
}

// OOXML packages contain a few UTF-8 XML parts. Store without compression.
bool package(QIODevice &out, const QMap<QString, QString> &parts) {
    QByteArray directory;
    auto u16 = [](quint16 n) { return QByteArray().append(char(n)).append(char(n >> 8)); };
    auto u32 = [&](quint32 n) { return u16(n) + u16(n >> 16); };
    for (auto it = parts.cbegin(); it != parts.cend(); ++it) {
        auto name = it.key().toUtf8(), data = it.value().toUtf8();
        quint32 crc = 0xffffffff;
        for (uchar b : data) {
            crc ^= b;
            for (int i = 0; i < 8; ++i)
                crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
        }
        auto header = u16(20) + u16(0) + u16(0) + u16(0) + u16(33) + u32(~crc) + u32(data.size()) +
                      u32(data.size()) + u16(name.size()) + u16(0);
        directory += u32(0x02014b50) + u16(20) + header + QByteArray(10, 0) + u32(out.pos()) + name;
        auto entry = u32(0x04034b50) + header + name + data;
        if (out.write(entry) != entry.size())
            return false;
    }
    auto end = u32(0x06054b50) + u32(0) + u16(parts.size()) + u16(parts.size()) + u32(directory.size()) +
               u32(out.pos()) + u16(0);
    return out.write(directory + end) == directory.size() + end.size();
}
QString xml(QString t) {
    return t.remove(QRegularExpression("[\\x00-\\x08\\x0b\\x0c\\x0e-\\x1f]")).toHtmlEscaped();
}
bool office(QIODevice &out, QString text, bool word) {
    const QString rel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
    const QString sheet = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
    const QString path = word ? "word/document.xml" : "xl/workbook.xml";
    auto relationship = [&](QString kind, QString target) {
        return "<Relationships "
               "xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" "
               "Type=\"" +
               rel + "/" + kind + "\" Target=\"" + target + "\"/></Relationships>";
    };
    auto part = [](QString target, QString type) {
        return "<Override PartName=\"/" + target +
               "\" ContentType=\"application/vnd.openxmlformats-officedocument." + type + "+xml\"/>";
    };
    QMap<QString, QString> parts;
    parts["_rels/.rels"] = relationship("officeDocument", path);
    parts["[Content_Types].xml"] =
        QString("<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default "
                "Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>") +
        part(path, word ? "wordprocessingml.document.main" : "spreadsheetml.sheet.main") +
        (word ? QString() : part("xl/worksheets/sheet1.xml", "spreadsheetml.worksheet")) + "</Types>";
    QString body;
    bool inTable = false;
    auto paragraph = [](QString t, bool heading) {
        return QString("<w:p><w:r>") + (heading ? "<w:rPr><w:b/><w:sz w:val=\"30\"/></w:rPr>" : "") +
               "<w:t xml:space=\"preserve\">" + xml(t) + "</w:t></w:r></w:p>";
    };
    QString fence;
    static const QRegularExpression opening(R"(^(`{3,}|~{3,}))");
    for (auto line : text.split('\n')) {
        if (fence.isEmpty()) {
            fence = opening.match(line).captured(1);
            if (!fence.isEmpty()) {
                if (word && inTable) body += "</w:tbl>";
                inTable = false;
                continue;
            }
        } else {
            if (line.trimmed() == fence)
                fence.clear();
            else if (word)
                body += paragraph(line, false);
            else
                body += "<row><c t=\"inlineStr\"><is><t xml:space=\"preserve\">" + xml(line) + "</t></is></c></row>";
            continue;
        }
        line = line.trimmed();
        if (line.contains('|') && !line.contains(QRegularExpression("[^ |:\\-]")))
            continue;
        bool table = line.count('|') >= 2;
        if (word && inTable && !table)
            body += "</w:tbl>";
        if (word && !inTable && table)
            body += "<w:tbl><w:tblPr><w:tblW w:w=\"5000\" w:type=\"pct\"/></w:tblPr>";
        inTable = table;
        const bool heading = line.startsWith('#');
        line.remove(QRegularExpression("^#{1,6} ")).remove("**");
        if (table && line.startsWith('|'))
            line.remove(0, 1);
        if (table && line.endsWith('|'))
            line.chop(1);
        auto cells = table ? line.split('|') : line.split('\t');
        if (word && !table) {
            body += paragraph(line, heading);
            continue;
        }
        body += word ? "<w:tr>" : "<row>";
        for (auto value : cells) {
            value = value.trimmed();
            if (word)
                body += "<w:tc>" + paragraph(value, false) + "</w:tc>";
            else
                body += "<c t=\"inlineStr\"><is><t xml:space=\"preserve\">" + xml(value) + "</t></is></c>";
        }
        body += word ? "</w:tr>" : "</row>";
    }
    if (word) {
        if (inTable)
            body += "</w:tbl>";
        parts[path] =
            "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>" +
            body + "</w:body></w:document>";
    } else {
        parts[path] = "<workbook xmlns=\"" + sheet + "\" xmlns:r=\"" + rel +
                      "\"><sheets><sheet name=\"OCR\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>";
        parts["xl/_rels/workbook.xml.rels"] = relationship("worksheet", "worksheets/sheet1.xml");
        parts["xl/worksheets/sheet1.xml"] =
            "<worksheet xmlns=\"" + sheet + "\"><sheetData>" + body + "</sheetData></worksheet>";
    }
    return package(out, parts);
}

bool searchable(QIODevice &out, const QList<const ScanPage *> &pages, int dpi) {
    QPdfWriter pdf(&out);
    pdf.setResolution(dpi);
    QPainter paint;
    for (auto *page : pages) {
        auto image = page->render(dpi);
        if (image.isNull())
            return false;
        pdf.setPageSize(
            QPageSize(QSizeF(image.size()) * 72. / dpi, QPageSize::Point, "OCR", QPageSize::ExactMatch));
        pdf.setPageMargins(QMarginsF());
        if (!paint.isActive()) {
            if (!paint.begin(&pdf))
                return false;
        } else if (!pdf.newPage())
            return false;
        const auto lines = formatted(normalized(page->text), true).split('\n', Qt::SkipEmptyParts);
        // Estimate line bands from ink density when the model supplies no boxes.
        const auto gray = image.convertToFormat(QImage::Format_Grayscale8);
        QList<QRect> bands;
        QRect band;
        for (int y = 0; y < gray.height(); ++y) {
            auto row = gray.constScanLine(y);
            int left = gray.width(), right = 0, n = 0;
            for (int x = 0; x < gray.width(); ++x)
                if (row[x] < 155) {
                    left = qMin(left, x);
                    right = x;
                    ++n;
                }
            if (n > gray.width() / 400) {
                if (!band.isNull() && y - band.bottom() > qMax(3, dpi / 40)) {
                    bands << band;
                    band = {};
                }
                band |= QRect(left, y, right - left + 1, 1);
            }
        }
        if (!band.isNull())
            bands << band;
        for (int i = 0; i < lines.size(); ++i) {
            auto line = lines[i].trimmed();
            if (line.isEmpty())
                continue;
            const auto rect =
                bands.size() >= lines.size()
                    ? bands[i * bands.size() / lines.size()]
                    : QRect(pdf.width() / 20, (i + 1) * pdf.height() / (lines.size() + 2), pdf.width() * 9 / 10,
                            qMax(1, qMin(dpi / 6, int(pdf.height() / (lines.size() + 2)))));
            QFont font;
            font.setPixelSize(qMax(rect.height(), 1));
            paint.setFont(font);
            QFontMetricsF fm(font, paint.device());
            paint.save();
            paint.translate(rect.topLeft());
            paint.scale(rect.width() / qMax(1., fm.horizontalAdvance(line)), rect.height() / fm.height());
            paint.drawText(QPointF(0, fm.ascent()), line);
            paint.restore();
        }
        paint.drawImage(QRect(0, 0, pdf.width(), pdf.height()), image);
    }
    return paint.end();
}
} // namespace
QString Documents::html() const { return formatted(normalized(text())); }
QUrl Documents::destination(QString ext) const {
    auto folder =
        options.value("folder", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
    if (current < 0 || ext.isEmpty())
        return QUrl::fromLocalFile(folder);
    return QUrl::fromLocalFile(
        QDir(folder).filePath(QFileInfo(items[current].title).completeBaseName() + "-OCR." + ext));
}
void Documents::save(QUrl target, QString ext, bool batch, bool split, bool overwrite) {
    if (busy() || current < 0 || !target.isLocalFile())
        return;
    const bool folder = batch || split;
    auto path = target.toLocalFile();
    if (folder && !QFileInfo(path).isDir())
        return notify("请选择输出文件夹");
    if (!folder && !path.endsWith("." + ext, Qt::CaseInsensitive))
        path += "." + ext;
    QMap<QString, QList<int>> files;
    QSet<QString> names;
    QMap<QString, QString> outputs;
    int omitted = 0;
    for (int i = 0; i < items.size(); ++i) {
        const auto &p = items[i];
        if (!batch && (p.file != items[current].file || (p.file.isEmpty() && current != i)))
            continue;
        if (p.text.trimmed().isEmpty()) {
            ++omitted;
            continue;
        }
        auto base = QFileInfo(p.title).completeBaseName() + "-OCR";
        if (split)
            base += QString("-%1").arg(p.number + 1, 3, 10, QChar('0'));
        auto key = p.file.isEmpty() ? QString("clip%1").arg(i) : p.file;
        if (split)
            key = QString::number(i);
        if (!outputs.contains(key)) {
            auto name = base;
            for (int n = 2; names.contains(name.toCaseFolded()); ++n)
                name = base + QString("-%1").arg(n);
            names.insert(name.toCaseFolded());
            outputs[key] = folder ? QDir(path).filePath(name + "." + ext) : path;
        }
        files[outputs[key]] << i;
    }
    if (files.isEmpty())
        return notify("没有可导出的结果");
    int existing = 0;
    for (auto &file : files.keys()) {
        auto info = QFileInfo(file);
        if (info.isSymLink())
            return notify("请勿覆盖符号链接");
        if (!info.exists())
            continue;
        for (auto &p : std::as_const(items))
            if (p.file == info.canonicalFilePath())
                return notify("不能覆盖原始文件");
        ++existing;
    }
    if (existing && !overwrite) {
        emit conflict(QString("有 %1 个文件已存在，确定覆盖？").arg(existing));
        return;
    }
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        QStringList parts;
        QList<const ScanPage *> group;
        for (auto i : it.value()) {
            group << &items[i];
            if (ext != "pdf") parts << normalized(items[i].text);
        }
        const auto content = parts.join(options.value("merge").toBool() ? "\n" : "\n\n");
        QSaveFile file(it.key());
        if (!file.open(QIODevice::WriteOnly))
            return notify("无法写入 " + it.key());
        bool ok = false;
        if (ext == "pdf")
            ok = searchable(file, group, dpi());
        else if (ext == "docx" || ext == "xlsx")
            ok = office(file, content, ext == "docx");
        else {
            auto data = (ext == "html"  ? formatted(content)
                         : ext == "txt" ? formatted(content, true)
                                        : content)
                            .toUtf8();
            ok = file.write(data) == data.size();
        }
        if (!ok || !file.commit())
            return notify("导出失败，请检查原件和剩余空间");
        for (auto i : it.value())
            items[i].dirty = false;
    }
    prefer("folder", folder ? path : QFileInfo(path).absolutePath());
    notify(QString("已导出 %1 个文件").arg(files.size()) +
           (omitted ? QString(" · 略过 %1 页空结果").arg(omitted) : ""));
}
