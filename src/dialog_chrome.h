#pragma once
#include "panel.h"
#include <QComboBox>
#include <QDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <QWindow>

namespace yiban {

class StyledCombo:public QComboBox {
    bool dark=false;
public:
    explicit StyledCombo(bool dk=false,QWidget* parent=nullptr):QComboBox(parent),dark(dk){
        setCursor(Qt::PointingHandCursor);
    }
    void showPopup() override {
        polishCombo(this,dark);
        QComboBox::showPopup();
    }
protected:
    void paintEvent(QPaintEvent* e) override {
        QComboBox::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QString col=isEnabled()?(dark?"#9fb0d6":"#5b6887"):(dark?"#4d597c":"#a3adc4");
        icon("down",col).paint(&p,QRect(width()-24,(height()-14)/2,14,14));
    }
};
class RoundedDialog:public QDialog {
    bool dark=false;
public:
    explicit RoundedDialog(QWidget* parent,bool dk,const QString& title):QDialog(parent,Qt::Dialog|Qt::FramelessWindowHint),dark(dk){
        setAttribute(Qt::WA_TranslucentBackground);
        setWindowTitle(title);
    }
    QHBoxLayout* makeHeader(const QString& title,const QString& subtitle={}){
        auto* row=new QHBoxLayout;
        row->setContentsMargins(0,0,0,4);
        auto* ic=new QLabel;
        ic->setPixmap(QIcon("assets/logo.png").pixmap(QSize(22,22)));
        ic->setStyleSheet("border:0;background:transparent;");
        auto* ttl=new QLabel(title);
        ttl->setStyleSheet(QString("border:0;background:transparent;font-size:15px;font-weight:700;color:%1;").arg(dark?"#edf1ff":"#192847"));
        row->addWidget(ic);
        row->addWidget(ttl);
        if(!subtitle.isEmpty()){
            auto* sub=new QLabel(subtitle);
            sub->setStyleSheet(QString("border:0;background:transparent;font-size:11.5px;color:%1;").arg(dark?"#8e9cbe":"#6f7d9b"));
            row->addWidget(sub);
        }
        row->addStretch();
        auto* closeBtn=new QPushButton;
        closeBtn->setObjectName("dlgClose");
        closeBtn->setFixedSize(28,28);
        closeBtn->setCursor(Qt::PointingHandCursor);
        closeBtn->setIcon(icon("close",dark?"#b8c5e6":"#56658a"));
        closeBtn->setIconSize({15,15});
        closeBtn->setStyleSheet(QString("QPushButton#dlgClose{background:transparent;border:0;border-radius:7px;}QPushButton#dlgClose:hover{background:%1;}").arg(dark?"#283157":"#e7eaf7"));
        connect(closeBtn,&QPushButton::clicked,this,&QDialog::reject);
        row->addWidget(closeBtn);
        return row;
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient bg(0,0,width(),height());
        if(dark){
            bg.setColorAt(0,QColor("#11162b"));
            bg.setColorAt(1,QColor("#161d37"));
            p.setBrush(bg);
            p.setPen(QColor("#2f3961"));
        }else{
            bg.setColorAt(0,QColor("#f5f6fe"));
            bg.setColorAt(1,QColor("#fafbff"));
            p.setBrush(bg);
            p.setPen(QColor("#d5dcf2"));
        }
        p.drawRoundedRect(QRectF(.5,.5,width()-1,height()-1),16,16);
    }
    void mousePressEvent(QMouseEvent* e) override {
        if(e->button()==Qt::LeftButton && e->pos().y()<48 && windowHandle())
            windowHandle()->startSystemMove();
        QDialog::mousePressEvent(e);
    }
};
inline void showNotice(QWidget* parent,bool dark,const QString& title,const QString& body,bool warn=false){
    RoundedDialog dlg(parent,dark,title);
    dlg.resize(396,158);
    auto* lay=new QVBoxLayout(&dlg);
    lay->setContentsMargins(18,14,18,15);
    lay->setSpacing(10);
    lay->addLayout(dlg.makeHeader(title));
    auto* card=new QWidget;
    card->setObjectName("noticeCard");
    card->setStyleSheet(QString("#noticeCard{background:%1;border:1px solid %2;border-radius:10px;}")
        .arg(dark?"#1b2240":"#ffffff",dark?"#2f3961":"#dfe4f4"));
    auto* cl=new QHBoxLayout(card);
    cl->setContentsMargins(14,12,14,12);
    cl->setSpacing(10);
    auto* dot=new QLabel("●");
    dot->setStyleSheet(QString("font-size:11px;border:0;background:transparent;color:%1;").arg(warn?"#f59e0b":"#3b82f6"));
    auto* msg=new QLabel(body);
    msg->setWordWrap(true);
    msg->setStyleSheet(QString("font-size:13px;border:0;background:transparent;color:%1;").arg(dark?"#e6ecff":"#1d2a49"));
    cl->addWidget(dot,0,Qt::AlignVCenter);
    cl->addWidget(msg,1,Qt::AlignVCenter);
    lay->addWidget(card,1);
    auto* row=new QHBoxLayout;
    row->addStretch();
    auto* ok=new QPushButton("知道了");
    ok->setCursor(Qt::PointingHandCursor);
    ok->setStyleSheet(QString("QPushButton{background:%1;color:white;border:0;border-radius:8px;padding:7px 18px;font-size:12.5px;font-weight:600;}QPushButton:hover{background:%2;}")
        .arg(dark?"#6558f5":"#594df1",dark?"#7367fa":"#4c41dc"));
    QObject::connect(ok,&QPushButton::clicked,&dlg,&QDialog::accept);
    row->addWidget(ok);
    lay->addLayout(row);
    dlg.exec();
}
inline QString formatModelDisplay(const QString& pathOrName){
    // Use completeBaseName() so "qwen2.5-3b-..." is NOT truncated at the first dot!
    const QString stem=QFileInfo(pathOrName).completeBaseName();
    if(stem.isEmpty()) return {};
    static const QRegularExpression qwenRe(R"(qwen(\d+(?:\.\d+)?)[-_\s]*(\d+(?:\.\d+)?b))",QRegularExpression::CaseInsensitiveOption);
    auto m=qwenRe.match(stem);
    if(m.hasMatch()){
        return QString("Qwen%1 %2").arg(m.captured(1),m.captured(2).toUpper());
    }
    return stem.left(18);
}

} // namespace yiban
