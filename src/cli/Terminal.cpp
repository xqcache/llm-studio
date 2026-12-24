#include "Terminal.h"
#include "Console.h"
#include <csignal>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <poll.h>
#include <termios.h>
#include <sys/ioctl.h>
#endif

namespace Cli {
namespace {
volatile std::sig_atomic_t closing=0;
void stop(int) { closing=1; }
void writeScreen(const QString &text) {
#ifdef Q_OS_WIN
    DWORD written;
    WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE), text.utf16(), DWORD(text.size()), &written, nullptr);
#else
    send(stdout,text.toUtf8());
#endif
}
}

struct Terminal::State {
    bool active=false;
    QStringList last;
    using Handler=void(*)(int);
    Handler interrupt{},terminate{};
#ifdef Q_OS_WIN
    HANDLE in=GetStdHandle(STD_INPUT_HANDLE),out=GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD inputMode{},outputMode{};
#else
    termios saved{};
    Handler hangup{};
    bool paste=false;
    QStringDecoder decoder{QStringDecoder::Utf8};
    int readByte(int ms) {
        pollfd p{STDIN_FILENO,POLLIN,0};
        int n=::poll(&p,1,ms);
        if (n<0) return errno==EINTR ? 0 : Quit;
        if (!n) return 0;
        unsigned char ch;
        return ::read(STDIN_FILENO,&ch,1)==1 ? int(ch) : Quit;
    }
#endif
};

Terminal::Terminal() : state(std::make_unique<State>()) { enter(); }
Terminal::~Terminal() { leave(); }

void Terminal::enter() {
    auto &s=*state;
    if (s.active) return;
    closing=0;
#ifdef Q_OS_WIN
    if (!GetConsoleMode(s.in,&s.inputMode) || !GetConsoleMode(s.out,&s.outputMode) ||
        !SetConsoleMode(s.out,s.outputMode|ENABLE_VIRTUAL_TERMINAL_PROCESSING|ENABLE_PROCESSED_OUTPUT))
        fail(1,"Use a VT-compatible console or --once");
    if (!SetConsoleMode(s.in,(s.inputMode|ENABLE_EXTENDED_FLAGS)&
        ~(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT|ENABLE_QUICK_EDIT_MODE))) {
        SetConsoleMode(s.out,s.outputMode);
        fail(1,"Cannot set console input mode");
    }
#else
    if (tcgetattr(STDIN_FILENO,&s.saved)) fail(1,"Cannot read terminal settings");
    auto mode=s.saved;
    mode.c_lflag &= ~(ECHO|ICANON|IEXTEN|ISIG);
    mode.c_iflag &= ~(IXON|ICRNL);
    mode.c_cc[VMIN]=1;
    mode.c_cc[VTIME]=0;
    if (tcsetattr(STDIN_FILENO,TCSANOW,&mode)) fail(1,"Cannot set terminal input mode");
    s.hangup=std::signal(SIGHUP,stop);
#endif
    s.interrupt=std::signal(SIGINT,stop);
    s.terminate=std::signal(SIGTERM,stop);
    s.active=true;
    s.last.clear();
    writeScreen("\033[?1049h\033[?25l\033[?2004h\033[2J");
}

void Terminal::leave() {
    auto &s=*state;
    if (!s.active) return;
    s.active=false;
    writeScreen("\033[0m\033[?2004l\033[?25h\033[?1049l");
#ifdef Q_OS_WIN
    SetConsoleMode(s.in,s.inputMode);
    SetConsoleMode(s.out,s.outputMode);
#else
    tcsetattr(STDIN_FILENO,TCSANOW,&s.saved);
    std::signal(SIGHUP,s.hangup);
#endif
    std::signal(SIGINT,s.interrupt);
    std::signal(SIGTERM,s.terminate);
}

QSize Terminal::size() const {
#ifdef Q_OS_WIN
    CONSOLE_SCREEN_BUFFER_INFO i;
    if (GetConsoleScreenBufferInfo(state->out,&i))
        return {i.srWindow.Right-i.srWindow.Left+1,i.srWindow.Bottom-i.srWindow.Top+1};
#else
    winsize s{};
    if (!ioctl(STDOUT_FILENO,TIOCGWINSZ,&s) && s.ws_col && s.ws_row) return {s.ws_col,s.ws_row};
#endif
    return {80,24};
}

void Terminal::draw(const QStringList &rows) {
    auto &last=state->last;
    QString frame;
    if (last.size()!=rows.size()) { frame="\033[2J"; last.clear(); }
    for (int i=0;i<rows.size();++i) {
        if (i<last.size() && rows[i]==last[i]) continue;
        frame+=QString("\033[%1;1H\033[2K").arg(i+1)+rows[i]+"\033[0m";
    }
    if (!frame.isEmpty()) writeScreen(frame);
    last=rows;
}

int Terminal::key(bool editing,int waitMs) {
    if (closing) return Quit;
    auto &s=*state;
#ifdef Q_OS_WIN
    auto wait=WaitForSingleObject(s.in,waitMs);
    if (wait==WAIT_TIMEOUT) return 0;
    INPUT_RECORD event;
    DWORD read;
    if (wait!=WAIT_OBJECT_0 || !ReadConsoleInputW(s.in,&event,1,&read)) return Quit;
    if (!read || event.EventType!=KEY_EVENT || !event.Event.KeyEvent.bKeyDown) return 0;
    auto k=event.Event.KeyEvent;
    switch (k.wVirtualKeyCode) {
    case VK_UP: return Up;
    case VK_DOWN: return Down;
    case VK_LEFT: return Left;
    case VK_RIGHT: return Right;
    case VK_PRIOR: return PageUp;
    case VK_NEXT: return PageDown;
    case VK_HOME: return Home;
    case VK_END: return End;
    default: return k.uChar.UnicodeChar<128 ? k.uChar.UnicodeChar : (editing ? 0x10000+k.uChar.UnicodeChar : 0);
    }
#else
    int ch=s.readByte(waitMs);
    if (ch!=27) {
        if (ch<=0) return ch;
        if (s.paste && (!editing || ch<32 || ch==127)) return 0;
        if (ch<128) return ch;
        if (!editing) return 0;
        const QString decoded=s.decoder(QByteArray(1,char(ch)));
        return decoded.isEmpty()?0:0x10000+int(decoded.toUcs4().first());
    }
    int second=s.readByte(35);
    if (!second) return s.paste ? 0 : 27;
    if (second!='[' && second!='O') return 0;
    QByteArray seq;
    for (int i=0;i<16;++i) {
        int c=s.readByte(35);
        if (c<=0) return c;
        seq+=char(c);
        if (c>=64 && c<=126) break;
    }
    if (seq=="200~") s.paste=true;
    if (seq=="201~") s.paste=false;
    if (s.paste) return 0;
    if (seq=="A") return Up;
    if (seq=="B") return Down;
    if (seq=="C") return Right;
    if (seq=="D") return Left;
    if (seq=="H" || seq=="1~") return Home;
    if (seq=="F" || seq=="4~") return End;
    if (seq=="5~") return PageUp;
    if (seq=="6~") return PageDown;
    return 0;
#endif
}
}
