#include "ModelNames.h"

namespace Cli {
namespace {
const QString aliasesFile = "config/model-aliases.json";

QString generatedAlias(const Map &model) {
    QString base = name(model).section('/', -1).toLower();
    base.replace(QRegularExpression(R"([^\p{L}\p{N}.]+)"), "-");
    base.remove(QRegularExpression("^[.-]+|[.-]+$"));
    base.remove(QRegularExpression("-gguf$"));
    // Use the first standalone scale, e.g. 35B in a 35B-A3B model.
    static const QRegularExpression scale(R"([-_](\d+(?:\.\d+)?[bm])(?:[-.]|$))");
    const auto match = scale.match(base);
    if (match.hasMatch() && match.capturedStart() > 0)
        return base.left(match.capturedStart()) + ":" + match.captured(1);
    base.remove(QRegularExpression("-0$"));
    if (base.isEmpty()) base = idOf(model);
    const auto quant = model.value("quant").toString().toLower();
    static const QRegularExpression tag("^[a-z0-9][a-z0-9._-]{0,15}$");
    if (tag.match(quant).hasMatch() && !base.endsWith("-" + quant)) base += ":" + quant;
    return base;
}

Map choose(const List &matches) {
    if (matches.size() == 1) return matches.first().toMap();
    QStringList choices;
    for (const auto &v : matches) {
        const auto m = v.toMap();
        auto line = QStringList{idOf(m), m.value("repo", name(m)).toString(), m.value("quant").toString(),
                                m.value("editionLabel").toString()}.join("  ").trimmed();
        line.remove(QRegularExpression(R"([\x00-\x1f\x7f-\x9f])"));
        choices << QString::number(choices.size()+1) + ") " + line;
    }
    const auto options = choices.join('\n');
    if (json || !terminal())
        fail(3, tr("Multiple matches. Use a model ID:\n","匹配多个模型，请指定模型 ID：\n") + options);
    send(stderr, (options + tr("\nSelect a number (Enter to cancel): ",
                              "\n请输入模型序号，回车取消：")).toUtf8());
    const auto answer = consoleInput().readLine().trimmed();
    if (answer.isEmpty()) fail(5,tr("Canceled","已取消"));
    const int index = answer.toInt();
    if (index < 1 || index > matches.size()) fail(2,tr("Invalid selection","无效的序号"));
    return matches.at(index-1).toMap();
}
} // namespace

Map modelLocation(const Map &model) {
    QString weight;
    QStringList paths;
    for (const auto &item : model.value("files").toList()) {
        const auto file = item.toMap();
        const auto rel = "models/" + file.value("path").toString();
        if (!under(home(),rel)) continue;
        const QFileInfo info(path(rel));
        if (!info.isFile()) continue;
        const auto absolute = QDir::toNativeSeparators(info.absoluteFilePath());
        paths << absolute;
        if (weight.isEmpty() && file.value("role")=="weight") weight = absolute;
    }
    if (weight.isEmpty()) return {};
    return {{"directory",QDir::toNativeSeparators(QFileInfo(weight).absolutePath())},
            {"weightPath",weight},{"filePaths",paths}};
}

ModelSelector takeSelector(QStringList &args) {
    ModelSelector selector;
    if (args.value(0) == "--alias") {
        selector.byAlias = true;
        args.removeFirst();
    } else if (args.value(0).startsWith("--alias=")) {
        selector.byAlias = true;
        args[0] = args[0].mid(8);
    }
    if (args.isEmpty() || args.first().trimmed().isEmpty() || args.first().startsWith('-'))
        fail(2,tr("Expected MODEL or --alias NAME","请指定模型 ID 或 --alias 别名"));
    selector.text = args.takeFirst();
    return selector;
}

ModelNames::ModelNames() : overrides(readConfig(aliasesFile)) {}

QString ModelNames::alias(const Map &model) const {
    const auto custom = overrides.value(idOf(model)).toString();
    return custom.isEmpty() ? generatedAlias(model) : custom;
}

Map ModelNames::resolve(const List &entries, const ModelSelector &selector,
                        const QString &quant, bool allowMissing) const {
    const auto &query = selector.text;
    List exact, matches;
    for (const auto &v : entries) {
        const auto m = v.toMap();
        if (idOf(m).isEmpty()) continue;
        const bool id = !selector.byAlias && idOf(m) == query;
        if (!quant.isEmpty() && m.value("quant").toString().compare(quant, Qt::CaseInsensitive)) {
            if (id) fail(4,tr("Model ID does not match quantization","指定模型 ID 与量化版本不符"));
            continue;
        }
        if (id) {
            exact << v;
            continue;
        }
        QStringList names{alias(m), m.value("alias").toString()};
        if (!selector.byAlias)
            names << idOf(m) << name(m) << m.value("repo").toString()
                  << m.value("repo").toString().section('/', -1);
        if (names.contains(query, Qt::CaseInsensitive)) matches << v;
    }
    if (exact.size() > 1) fail(3,tr("Duplicate model ID","模型 ID 重复，请检查登记信息"));
    if (!exact.isEmpty()) return exact.first().toMap();
    if (!matches.isEmpty()) return choose(matches);
    if (allowMissing && !selector.byAlias) return {};
    fail(4,tr("Local model not found","未找到本地模型"));
}

void changeAlias(QStringList args) {
    const auto action = args.value(0);
    const bool reset = action == "reset";
    if ((action != "set" && !reset) || args.size() != (reset ? 2 : 3))
        fail(2,tr("Invalid or missing arguments.","参数有误或不完整。"));
    const auto id = args[1];
    const auto value = args.value(2);
    static const QRegularExpression valid(R"(\A[\p{L}\p{N}][\p{L}\p{N}._:-]{0,63}\z)");
    if (!reset && !valid.match(value).hasMatch())
        fail(2,tr("Invalid alias. Use 1-64 letters, digits or . _ : -",
                  "别名需以字母、中文或数字开头，最多 64 个字符，可含 . _ : -"));
    if (!QDir().mkpath(path("run/studio-windows"))) fail(1,"Cannot open workspace");
    Guard guard;
    if (!guard.locked) fail(3,tr("Workspace busy","工作空间正忙"));
    Map selected;
    for (const auto &v : models()) {
        const auto item = v.toMap();
        if (id.isEmpty() || idOf(item) != id) continue;
        if (!selected.isEmpty()) fail(3,tr("Duplicate model ID","模型 ID 重复"));
        selected = item;
    }
    if (selected.isEmpty()) fail(4,tr("Use a model ID from 'modelisle list'","请指定 modelisle list 中的模型 ID"));
    auto custom = readConfig(aliasesFile);
    if (reset) custom.remove(id);
    else custom[id] = value;
    if (!write(aliasesFile,custom)) fail(1,tr("Cannot save aliases","无法保存别名"));
    const auto current = reset ? generatedAlias(selected) : value;
    print({{"id",id},{"cliAlias",current}},id+"  "+current);
}
} // namespace Cli
