#pragma once
#include "Console.h"

namespace Cli::Tui {
enum Ink { Text, Dim, Edge, Mint, Blue, Amber, Purple, Red, Focus, Tab,
           Title, Speed, Watts, SpeedBar, PowerBar, SpeedAlt, PowerAlt, SpeedAltBar, PowerAltBar, Count };

// All terminal escapes originate here. Cell coordinates stay independent of
// ANSI length, combining characters and the byte length of UTF-8 labels.
inline QStringList wrap(QString text,int limit,bool clip=false) {
    static const QRegularExpression controls("[\\x00-\\x1f\\x7f-\\x9f\\x{2028}-\\x{202e}\\x{2066}-\\x{2069}]");
    text.replace(controls," ");
    QStringList lines;
    if (limit<1) return lines;
    QTextBoundaryFinder f(QTextBoundaryFinder::Grapheme,text);
    int used=0;
    qsizetype start=0,pos=0;
    for (auto end=f.toNextBoundary();end>=0;end=f.toNextBoundary()) {
        int n=cells(QStringView(text).sliced(pos,end-pos));
        if (used+n>limit || (clip && used+n==limit && end<text.size())) {
            lines<<text.mid(start,pos-start)+(clip && used<limit?"…":"");
            if (clip) return lines;
            start=pos;
            used=0;
        }
        used+=n;
        pos=end;
    }
    lines<<text.mid(start);
    return lines;
}
inline int width(const QString &text) {
    int n=0;
    QTextBoundaryFinder f(QTextBoundaryFinder::Grapheme,text);
    qsizetype pos=0;
    for (auto end=f.toNextBoundary();end>=0;end=f.toNextBoundary()) {
        n+=cells(QStringView(text).sliced(pos,end-pos));
        pos=end;
    }
    return n;
}
class Canvas {
    struct Cell { QString glyph=" "; Ink ink=Text; };
    int w,h;
    QList<Cell> grid;
    QString styles[Count];
    bool colorBars=false;
    Cell &at(int x,int y) {return grid[y*w+x];}
    void clear(int x,int y,Ink ink) {
        if (!x || !at(x,y).glyph.isEmpty()) {
            if (x+1<w && at(x+1,y).glyph.isEmpty()) at(x+1,y)={};
        } else at(x-1,y)={};
        at(x,y)={" ",ink};
    }
public:
    bool ascii;
    Canvas(int cols,int rows,bool simple,bool light) :
        w(cols),h(rows),grid(w*h),ascii(simple) {
        if (qEnvironmentVariableIsSet("NO_COLOR")) return;
        const auto term=qgetenv("TERM"), colors=qgetenv("COLORTERM");
        const bool rgb=colors=="truecolor" || colors=="24bit" || term.contains("direct");
        const bool indexed=term.contains("256");
        const int dark[]={0xe2eaf6,0xa6b5cc,0x394b64,0x70e7be,0x86bbff,0xf6c575,0xc8afff,0xff969e,0x70e7be,0x70e7be};
        const int pale[]={0x182537,0x50617c,0x8294ae,0x006554,0x1157a1,0x935300,0x6e42a6,0xb02f40,0x005747,0x005747};
        const int d[]={253,146,60,121,111,222,183,210,121,121};
        const int p[]={234,60,103,23,25,94,97,124,23,23};
        const int basic[]={39,37,90,92,96,93,95,91,97,30};
        auto color=[&](int value,int index) {
            if (rgb) return QString("2;%1;%2;%3").arg(value>>16).arg((value>>8)&255).arg(value&255);
            return QString("5;%1").arg(index);
        };
        const auto panel=color(light?0xf5f8fc:0x101722,light?255:233);
        auto foreground=[&](int i){ return color(light?pale[i]:dark[i],light?p[i]:d[i]); };
        for (int i=0;i<Title;++i) {
            QString s="\033[0;";
            if (rgb || indexed) {
                auto bg=(i==Tab || i==Focus)?color(light?0xc3f3e8:0x163a40,light?195:23):panel;
                s+="48;"+bg+";38;"+foreground(i);
            } else {
                if (i==Tab) s+="106;";
                if (i==Focus) s+="44;";
                s+=QString::number(basic[i]);
            }
            styles[i]=s+((i==Tab || i==Focus)?";1m":"m");
        }
        auto bold=[&](Ink ink) { return styles[ink].chopped(1)+";1m"; };
        styles[Title]=bold(Text);
        styles[Speed]=bold(Mint);
        styles[Watts]=bold(Blue);
        // Paint a whole terminal cell, including the font's line spacing.
        // Alternate tones so separators never depend on block-glyph metrics.
        colorBars=!ascii && (rgb || indexed);
        if (colorBars) {
            auto bar=[&](const QString &tone) { return "\033[0;48;"+tone+";38;"+panel+"m"; };
            auto cap=[&](const QString &tone) { return "\033[0;48;"+panel+";38;"+tone+"m"; };
            const auto mint=color(light?0x299582:0x439f85,light?30:72);
            const auto blue=color(light?0x427ec1:0x527fb9,light?32:68);
            styles[SpeedBar]=bar(foreground(Mint));
            styles[PowerBar]=bar(foreground(Blue));
            styles[SpeedAlt]=cap(mint);
            styles[PowerAlt]=cap(blue);
            styles[SpeedAltBar]=bar(mint);
            styles[PowerAltBar]=bar(blue);
        }
    }
    void fill(int x,int y,int n,Ink ink=Text) {
        if (y<0 || y>=h) return;
        for (int i=qMax(x,0);i<qMin(w,x+n);++i) clear(i,y,ink);
    }
    void put(int x,int y,int n,QString text,Ink ink=Text) {
        if (x<0 || y<0 || y>=h || n<=0 || x>=w) return;
        auto line=wrap(text,qMin(n,w-x),true).value(0);
        QTextBoundaryFinder f(QTextBoundaryFinder::Grapheme,line);
        qsizetype pos=0;
        for (auto end=f.toNextBoundary();end>=0;end=f.toNextBoundary()) {
            auto part=QStringView(line).sliced(pos,end-pos);
            int size=cells(part);
            if (size) {
                clear(x,y,ink);
                if (size==2) { clear(x+1,y,ink); at(x+1,y)={{},ink}; }
                at(x,y)={part.toString(),ink};
                x+=size;
            }
            pos=end;
        }
    }
    void right(int x,int y,int n,const QString &s,Ink ink=Text) {
        put(x+qMax(0,n-width(s)),y,n,s,ink);
    }
    void rule(int x,int y,int n,Ink ink=Edge) {
        put(x,y,n,QString(qMax(n,0),ascii?u'-':u'─'),ink);
    }
    void box(int x,int y,int n,int height,QString title,QString hint={},Ink border=Edge,Ink label=Mint) {
        if (height<2 || n<4) return;
        const auto end=y+height-1;
        rule(x,y,n,border);
        rule(x,end,n,border);
        for (int i=y+1;i<end;++i) {
            put(x,i,1,ascii?"|":"│",border);
            put(x+n-1,i,1,ascii?"|":"│",border);
        }
        put(x,y,1,ascii?"+":"╭",border);
        put(x+n-1,y,1,ascii?"+":"╮",border);
        put(x,end,1,ascii?"+":"╰",border);
        put(x+n-1,end,1,ascii?"+":"╯",border);
        put(x+2,y,n-4," "+title+" ",label==Mint?Speed:label==Blue?Watts:label);
        if (!hint.isEmpty() && width(title)+width(hint)+9<=n) right(x,y,n-2," "+hint+" ",Dim);
    }
    void column(int x,int base,int eighths,bool power) {
        const bool alt=colorBars && x%2;
        const auto color=power?(alt?PowerAlt:Blue):(alt?SpeedAlt:Mint);
        const auto body=power?(alt?PowerAltBar:PowerBar):(alt?SpeedAltBar:SpeedBar);
        const QString blocks=ascii?" .:-=+*#@":" ▁▂▃▄▅▆▇█";
        for (;eighths>0 && base>=0;eighths-=8,--base) {
            if (colorBars && eighths>=8)
                fill(x,base,1,body);
            else
                put(x,base,1,blocks.mid(qMin(8,eighths),1),color);
        }
    }
    void meter(int x,int y,int n,double p,Ink ink=Mint) {
        int full=qRound(qBound(0.,p,1.)*n);
        put(x,y,full,QString(full,ascii?u'#':u'━'),ink);
        put(x+full,y,n-full,QString(n-full,ascii?u'-':u'━'),Edge);
    }
    QStringList lines() {
        QStringList out;
        for (int y=0;y<h;++y) {
            QString line;
            Ink prev=Count;
            for (int x=0;x<w;++x) {
                const auto &c=at(x,y);
                if (c.ink!=prev) line+=styles[prev=c.ink];
                line+=c.glyph;
            }
            out<<line;
        }
        return out;
    }
};
}
