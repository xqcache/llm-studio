import QtQml

QtObject {
    readonly property bool hostResources: true
    readonly property int minContextK: atomic ? 8 : 2
    readonly property bool diskCache: false
    readonly property bool memoryBudget: false
    readonly property int maxContextK: 512
    readonly property bool local: !!win.editorProfile.localWorker
    readonly property bool atomic: win.editorProfile.engine === "atomic"
    readonly property bool strata: win.editorProfile.engine === "strata"
    readonly property bool cpuOnly: !atomic && (win.editorTool.current || "").endsWith(" cpu")
    readonly property var memoryFields: !local ? [] : atomic ?
        ["vramReserve", "expertRam", "threads", "promptBatch", "draftMode"] :
        strata ? ["vramReserve", "strataKv"] :
        (cpuOnly ? [] : ["gpuLayers"]).concat(["kvType", "flash", "threads", "batch"])
    readonly property var serviceFields: ["vision", "replyLimit", "temperature"]
    readonly property var quickFields: !local ? ["replyLimit", "temperature", "vision"] :
        atomic ? ["vision", "vramReserve", "expertRam", "threads", "draftMode"] :
        strata ? ["vision", "vramReserve", "strataKv"] :
        ["vision", cpuOnly ? "threads" : "gpuLayers", "kvType", "flash"]
    readonly property string memoryHint: !local ? qsTr("外部服务控制模型加载和资源分配。上下文和图片输入用于检查连接能力，设置不会改变外部进程。") :
        strata ? qsTr("首次启动会在 cache/strata 准备 GGUF 缓存，后续启动复用。原始模型保持不变。") :
        atomic ? qsTr("显存预留给桌面和其他程序。未放入显存的专家权重可缓存在系统内存中。") :
        qsTr("卸载层数越多，占用的显存越多。降低 KV 精度可节省长上下文的缓存空间。")
    readonly property string hint: !local ? qsTr("请填写服务在 /v1/models 公布的模型 ID。回复上限和温度随每次对话请求发送。") :
        atomic && win.draft.vision && studio.current.family === "Qwen4-35B-A3B" ?
        qsTr("Atomic r5 的 Qwen4 仅支持文本。图片配置会保留，如需纯文本请手动关闭图片输入。") :
        qsTr("回复上限和温度用于对话。启动前会检查服务，不会自动降低上下文或关闭图片输入。")
    readonly property var table: ({
        vramReserve: [qsTr("显存预留"), ["512", "1024", "1536", "2048", "3072", "4096"], ["512 MiB", "1 GiB", "1.5 GiB", "2 GiB", "3 GiB", "4 GiB"]],
        expertRam: [qsTr("专家缓存 (内存)"), ["auto", "4096", "8192", "12288", "16384"], [qsTr("自动"), "4 GiB", "8 GiB", "12 GiB", "16 GiB"]],
        threads: [qsTr("CPU 线程"), ["auto", "2", "4", "6", "8", "12", "16", "20", "24", "32"], [qsTr("自动"), "2", "4", "6", "8", "12", "16", "20", "24", "32"]],
        promptBatch: [qsTr("预填充批量"), ["auto", "128", "256", "512", "1024"], [qsTr("自动"), "128", "256", "512", "1024"]],
        draftMode: [qsTr("推测解码"), ["auto", "off"], [qsTr("自动"), qsTr("关闭")]],
        gpuLayers: [qsTr("GPU 卸载层数"), ["auto", "0", "8", "16", "24", "32", "all"], [qsTr("自动"), qsTr("仅 CPU"), "8", "16", "24", "32", qsTr("全部")]],
        strataKv: [qsTr("KV 缓存精度"), ["int8", "fp16", "k8v4", "q4_0"], ["INT8", "FP16", "K8/V4", "Q4_0"]],
        kvType: [qsTr("KV 缓存精度"), ["f16", "q8_0", "q4_0"], ["FP16", "Q8_0", "Q4_0"]],
        flash: ["Flash Attention", ["auto", "on", "off"], [qsTr("自动"), qsTr("开启"), qsTr("关闭")]],
        batch: [qsTr("处理批量"), ["256", "512", "1024", "2048", "4096"]],
        replyLimit: [qsTr("回复上限 (token)"), ["512", "1024", "2048", "4096", "8192", "16384"]],
        temperature: [qsTr("采样温度"), ["auto", "0", "0.2", "0.5", "0.7", "1.0"], [qsTr("引擎默认"), "0", "0.2", "0.5", "0.7", "1.0"]],
        vision: [local ? qsTr("配置图片输入") : qsTr("要求图片输入")]
    })
}
