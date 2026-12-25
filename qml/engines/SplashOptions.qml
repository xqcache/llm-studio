import QtQuick

QtObject {
    readonly property bool diskCache: true
    readonly property bool q4: studio.current.family === "Qwen4-35B-A3B"
    readonly property bool sparse: q4 || studio.current.family === "Qwen3.8-Flash-Next"
    readonly property bool experts: !["Qwen3.8-27B", "Flint"].includes(studio.current.family)
    readonly property bool vision: (studio.current.files || []).some(f => f.role === "vision")
    readonly property string hint: qsTr("仅监听 127.0.0.1。") + (studio.current.draft && win.draft.draftEnabled !== false ? qsTr("草稿模型：") + (library.drafts.find(d => d.folder === studio.current.draft)?.name || studio.current.draft) : "")
    readonly property var quickFields: ["vision", "kvFormat", "expertMemory", "sparseKvMemory", "idleRelease"].filter(k => k === "sparseKvMemory" || supported(k))
    readonly property var memoryFields: ["kvFormat", "sparseKvMemory", "expertMemory", "pleMemory", "persistentCache"].filter(k => k === "sparseKvMemory" || supported(k))
    readonly property var serviceFields: ["maxConcurrentRequests", "verifyRows", "vision", "idleRelease", "offline", "replyLimit", "temperature"].filter(k => k === "sparseKvMemory" || supported(k))
    function supported(key) {
        if (key === "sparseKvMemory" || key === "pleMemory")
            return sparse;
        if (key === "expertMemory")
            return experts;
        if (key === "verifyRows")
            return !!studio.current.draft && win.draft.draftEnabled !== false;
        if (key === "vision")
            return vision;
        return true;
    }
    property var table: ({
            kvFormat: [qsTr("KV 精度"), q4 ? ["nvfp4", "int8", "bf16"] : ["int8", "bf16"], q4 ? ["NVFP4", "INT8", "BF16"] : ["INT8", "BF16"]],
            expertMemory: [qsTr("专家缓存"), ["auto", "12G", "16G", "18G", "off"], [qsTr("自动"), "12 GiB", "16 GiB", "18 GiB", qsTr("全部常驻")]],
            pleMemory: [qsTr("PLE 行缓存"), ["auto", "256M", "512M", "1G"], [qsTr("自动"), "256 MiB", "512 MiB", "1 GiB"]],
            sparseKvMemory: [qsTr("KV 热缓存"), ["auto", "384M", "512M", "768M", "1024M", "1536M"], [qsTr("自动"), "384 MiB", "512 MiB", "768 MiB", "1024 MiB", "1536 MiB"]],
            idleRelease: [qsTr("空闲释放"), ["5m", "10m", "30m", "1h", "off"], [qsTr("5 分钟"), qsTr("10 分钟"), qsTr("30 分钟"), qsTr("1 小时"), qsTr("从不释放")]],
            maxConcurrentRequests: [qsTr("并发请求"), [1, 2, 3, 4, 5, 6, 7, 8]],
            verifyRows: [qsTr("草稿验证"), ["auto", "all"], [qsTr("自动"), qsTr("全部验证")]],
            persistentCache: [qsTr("持久化缓存")],
            replyLimit: [qsTr("回复上限 (token)"), ["512","1024","2048","4096","8192","16384"]],
            temperature: [qsTr("采样温度"), ["auto","0","0.2","0.5","0.7","1.0"], [qsTr("引擎默认"),"0","0.2","0.5","0.7","1.0"]],
            vision: [qsTr("多模态输入")],
            offline: [qsTr("离线加载")]
        })
}
