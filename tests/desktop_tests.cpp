#include "panel.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QThread>
#include <QStandardPaths>
#include <QMouseEvent>
#include <iostream>
using namespace yiban;

void spin(int ms) {
    QElapsedTimer t;t.start();
    while(t.elapsed()<ms){QApplication::processEvents();QThread::msleep(8);}
}
template<class F> void until(F success,const char* step) {
    QElapsedTimer t;t.start();
    while(!success() && t.elapsed()<12000)spin(25);
    if(!success())throw std::runtime_error(step);
    std::cout<<step<<" OK"<<std::endl;
}
template<class T> T* window(QString name){
    for(auto w:QApplication::topLevelWidgets())
        if(w->isVisible() && w->windowTitle()==name)return dynamic_cast<T*>(w);
    return nullptr;
}
QPushButton* at(QWidget* w,int x,int y){
    auto button=qobject_cast<QPushButton*>(w->childAt(x,y));
    if(!button)throw std::runtime_error("button hit test");
    std::cout<<button->toolTip().toStdString()<<std::endl;
    return button;
}
void mouse(QWidget* w,QEvent::Type type,QPoint point){
    QMouseEvent e(type,point,w->mapToGlobal(point),Qt::LeftButton,
             type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(w,&e);
}

int main(int argc,char** argv)try{
    QApplication app(argc,argv);
    auto shots=app.arguments().value(1);
    QDir::setCurrent(app.applicationDirPath());
    QStandardPaths::setTestModeEnabled(true);
    app.setApplicationName("YiBanDesktopTests");
    app.setQuitOnLastWindowClosed(false);
    app.setStyle("Fusion");
    QFont f("Microsoft YaHei UI");f.setPixelSize(14);app.setFont(f);
    app.setWindowIcon(QIcon("assets/brand.ico"));
    Panel panel;
    panel.show();
    spin(180);
    if(!shots.isEmpty())panel.grab().save(shots+"/main.png");
    at(&panel,500,100)->click();
    spin(50);
    QPlainTextEdit *input=nullptr,*output=nullptr;
    for(auto edit:panel.findChildren<QPlainTextEdit*>())
        if(edit->isReadOnly())output=edit;else input=edit;
    if(!input || !output || !input->isVisible())throw std::runtime_error("input");
    input->setPlainText("Outdated text");
    spin(150);
    input->setPlainText("New students can borrow books from the library. The meeting will start at nine tomorrow morning.");
    until([&]{return output->toPlainText().contains("明天");},"manual text");
    std::cout<<output->toPlainText().toStdString()<<std::endl;
    if(!shots.isEmpty())panel.grab().save(shots+"/text.png");
    at(&panel,435,33)->click();
    auto hist=[](){return window<QWidget>("译伴 · 本次记录");};
    until(hist,"history");
    if(!hist()->findChild<QTextBrowser*>()->toPlainText().contains("明天"))throw std::runtime_error("history empty");
    hist()->close();spin(80);
    auto webTab=at(&panel,294,99);webTab->click();
    if(!shots.isEmpty())panel.grab().save(shots+"/web.png");
    QLabel card;
    card.setWindowFlags(Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint);
    card.setStyleSheet("font:21px Arial;background:white;color:#182747;padding:15px;");
    card.setText("<div style='font-size:27px;font-weight:700;'>Welcome to the library</div><br>The new library opens next week.<br>All students can borrow books for free.");
    card.setGeometry(140,164,640,204);
    card.show();card.raise();
    at(&panel,310,565)->click();
    auto pad=[](){return window<Selection>("译伴 · 框选");};
    until(pad,"selection");
    auto p=pad();
    mouse(p,QEvent::MouseButtonPress,p->mapFromGlobal(card.geometry().topLeft()));
    mouse(p,QEvent::MouseButtonRelease,p->mapFromGlobal(card.geometry().bottomRight()));
    auto reader=window<Float>("译伴 · 网页翻译");
    if(!reader)throw std::runtime_error("reader");
    auto result=reader->findChild<QTextBrowser*>();
    until([&]{return result->toPlainText().contains("图书馆") && result->toPlainText().contains("免费");},"web OCR");
    std::cout<<result->toPlainText().toStdString()<<std::endl;
    if(!shots.isEmpty())reader->grab().save(shots+"/reader.png");
    QPushButton* toggle=nullptr;
    for(auto b:reader->findChildren<QPushButton*>()) if(b->toolTip().contains("暂停")){toggle=b;break;}
    if(!toggle)throw std::runtime_error("pause button");
    toggle->click();
    card.setText("<div style='font-size:27px;font-weight:700;'>A trip to London</div><br>The next train will leave in ten minutes.<br>Please bring your ticket with you.");
    spin(1200);
    if(!result->toPlainText().contains("图书馆"))throw std::runtime_error("pause");
    toggle->click();
    until([&]{return result->toPlainText().contains("伦敦");},"resume & scroll");
    std::cout<<result->toPlainText().toStdString()<<std::endl;
    for(auto stop:reader->findChildren<QPushButton*>())if(stop->toolTip().startsWith("停止")){stop->click();break;}
    until([&]{return panel.isVisible();},"stop");
    panel.close();spin(60);
    return 0;
}catch(const std::exception& e){std::cerr<<"FAILED: "<<e.what()<<std::endl;return 1;}
