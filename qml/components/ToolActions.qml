import QtQuick
import QtQuick.Layouts

RowLayout {
    id: controls
    required property var job
    visible: job.downloading
    Btn {
        text: controls.job.paused ? qsTr("继续") : qsTr("暂停")
        onClicked: controls.job.paused ? controls.job.resume() : controls.job.pause()
    }
    Btn {
        text: qsTr("取消")
        kind: "danger"
        onClicked: {
            const task = controls.job;
            win.ask(qsTr("取消工具下载？"), qsTr("清理本次下载的临时文件，保留已安装版本。"), qsTr("取消下载"), function () {
                task.cancel();
            });
        }
    }
}
