#pragma once
#include "engine.h"
#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QTextBrowser>
#include <QTimer>
#include <functional>

namespace yiban {
using Action=std::function<void()>;
QIcon icon(QString name,QString color="#697595");
QLabel* label(QWidget* owner,QRect rect,QString text,int px=14,QString color="#202c49",bool bold=false,Qt::Alignment align=Qt::AlignLeft|Qt::AlignVCenter);
QPushButton* button(QWidget* owner,QRect rect,QString text,QString symbol,QString tip,Action run,bool dark=false);
QString documentHtml(const Pairs& list,bool bilingual,int px,bool dark=false);
QString copyText(const Pairs& list,bool bilingual=false);
void boundedMove(QWidget* w,QPoint pos);

class Selection:public QWidget {
    QPoint start,end;
    bool held=false;
    std::function<void(QRect)> selected;
    Action abort;
public:
    Selection(QScreen*,std::function<void(QRect)> accept,Action cancel);
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void closeEvent(QCloseEvent*) override;
};

struct Style {
    bool dual=true;
    int px=26;
    int opacity=82;
    bool finalOnly=false;
};
struct Controls {
    Action pause, stop, select, history, save;
};
class Float:public QWidget {
    bool web,paused=false,hasText=false,provisional=false;
    bool protectedCapture=false;
    quint64 latestSegment=0;
    bool segmentFinal=false;
    bool resetScroll=false;

    Style& style;
    Controls controls;
    Pairs pairs;
    QWidget* bar;
    QLabel *status,*meter=nullptr;
    QPushButton *pauseButton,*dual;
    QTextBrowser* browser=nullptr;
    QTimer hideBar,clearAfter;
    QString hint;
    QRect back;
    QStringList zhLines,enLines;
    void arrange();
    void refresh();
    void fontDelta(int delta);
public:
    bool excluded() const {return protectedCapture;}
    Float(bool reader,Style& settings,Controls callbacks);
    void place(QRect area);
    void state(QString msg);
    void level(float peak);
    void content(Pairs lines,bool done,bool newPage=false,quint64 segment=0);
    void setPaused(bool value);
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void closeEvent(QCloseEvent*) override;
};
}
