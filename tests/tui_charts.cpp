#include "cli/TuiCanvas.h"
#include "cli/TuiMetrics.h"

using namespace Cli::Tui;

int main() {
    auto watts=[](const Sample &s){ return s.watts; };
    const QList<Sample> samples{{0,10},{2000,20},{4000,0}};
    auto bins=chartBins(samples,10,10000,2,watts);
    if (bins!=QList<double>{-1,-1,-1,-1,-1,10,15,20,10,0}) return 1;
    if (chartBins(samples,10,10000,0,watts)[6]>=0) return 2;
    if (chartBins({{0,12},{2000,-1},{4000,15}},10,10000,2,watts)[7]>=0) return 3;
    if (chartBins({{0,12},{4000,15}},10,10000,2,watts)[7]>=0) return 4;
    if (chartBins(samples,1,10000,2,watts).first()!=20) return 5;

    qunsetenv("NO_COLOR");
    qputenv("COLORTERM","truecolor");
    Canvas rgb(1,3,false,false);
    rgb.column(0,2,20,true);
    const auto lines=rgb.lines();
    if (!lines[0].contains("▄") || !lines[1].contains("48;2;134;187;255;") || lines[1]!=lines[2]) return 6;
    Canvas pair(2,2,false,false);
    pair.column(0,1,12,false);
    pair.column(1,1,12,false);
    const auto bars=pair.lines();
    if (!bars[0].contains("38;2;67;159;133m▄") || !bars[1].contains("48;2;67;159;133;")) return 9;
    qunsetenv("COLORTERM");
    qputenv("TERM","xterm-256color");
    Canvas indexed(1,1,false,true);
    indexed.column(0,0,8,false);
    if (!indexed.lines().first().contains("48;5;23;")) return 7;
    qputenv("NO_COLOR","1");
    Canvas plain(1,2,true,false);
    plain.column(0,1,12,false);
    if (plain.lines()!=QStringList{"=","@"}) return 8;
    return 0;
}
