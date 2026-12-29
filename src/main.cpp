#include "panel.h"
#include <QApplication>
#include <QDir>
#include <QStyleFactory>
#include <windows.h>

int main(int argc,char** argv) {
    HANDLE single=CreateMutexW(nullptr,FALSE,L"Local\\YiBan.Native.2.0");
    if(single && GetLastError()==ERROR_ALREADY_EXISTS){
        if(auto other=FindWindowW(nullptr,L"译伴 · 实时翻译"))PostMessageW(other,WM_APP+31,0,0);
        CloseHandle(single);
        return 0;
    }
    qputenv("KMP_BLOCKTIME","0");
    qputenv("OMP_WAIT_POLICY","PASSIVE");
    QApplication app(argc,argv);
    QDir::setCurrent(app.applicationDirPath());
    app.setQuitOnLastWindowClosed(false);
    app.setApplicationName("YiBan");
    app.setApplicationVersion("2.5.0");
    app.setWindowIcon(QIcon("assets/brand.ico"));
    app.setStyle(QStyleFactory::create("Fusion"));
    QFont font("Microsoft YaHei UI");font.setPixelSize(14);
    app.setFont(font);
    yiban::Panel panel;
    panel.show();
    int result=app.exec();
    if(single)CloseHandle(single);
    return result;
}
