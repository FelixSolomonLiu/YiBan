#pragma once
#include "jobs.h"
#include "audio.h"
#include "view.h"
#include <QSystemTrayIcon>
#include <QSettings>
#include <QPlainTextEdit>
#include <QComboBox>
#include <QPointer>
#include <QScreen>
#include <QMenu>

namespace yiban {
class Panel:public QWidget{
    enum Mode {Video,Web,Text};
    Mode mode=Video;
    bool live=false,paused=false,closing=false;
    Style styles[2]={{true,26,82},{true,18,92}};
    bool hotkeys[4]{};
    QSettings prefs;
    QPixmap lake;
    QPushButton* tabs[3]{};
    QPushButton *run,*dual[2][2]{};
    QLabel *keyHint,*hint,*sizes[2]{};
    QWidget* pages[3]{};
    QPlainTextEdit *source,*target;
    QComboBox *device,*speed,*period;
    QTimer typing,ticker;
    Float* floating=nullptr;
    QList<Selection*> pads;
    QRect region;
    QPointer<QScreen> display;
    QImage previous;
    Pairs history;
    QPointer<QWidget> records;
    QPointer<QTextBrowser> log;
    QSystemTrayIcon tray;
    QMenu menu;
    Jobs jobs;
    std::jthread capture;
    void layoutPanel();
    void options(int index);
    void switchTo(Mode page);
    void updateControls();
    void save();
    void showHistory();
    void remember(const Pairs&);
    void deliver(int token,Action fn);
    void fail(int token,QString message);
    void selectArea();
    void removePads();
    void snapshot();
    void runText();
    void streamText(int token,Jobs::Context&,QString,bool page);
    void videoKey();
    void listen();
    void submit(int token,bool best,Clip clip);
    void start();
    void pause();
    void stop(bool restore=true);
    void restoreWindow();
    void hotkey(int index);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void closeEvent(QCloseEvent*) override;
    bool nativeEvent(const QByteArray&,void*,qintptr*) override;
public:
    Panel();
    ~Panel();
};
}
