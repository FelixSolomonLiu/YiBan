import ctypes
import html
from PySide6.QtCore import Qt, Signal, QTimer, QRectF, QRect, QPoint, QSize, QEvent
from PySide6.QtGui import QColor, QPainter, QPen, QPainterPath, QCursor, QTextOption
from PySide6.QtWidgets import (QApplication, QWidget, QFrame, QToolButton, QLabel, QHBoxLayout,
                               QVBoxLayout, QTextBrowser, QSizeGrip, QGraphicsDropShadowEffect)
from art import font, icon, BLUE


def flow(box, parent=None, margin=(0,0,0,0), space=0):
    lay = box(parent)
    lay.setContentsMargins(*margin)
    lay.setSpacing(space)
    return lay


def tool(symbol, tip, fn, dark=False, label="", w=32, h=31, sz=17):
    b = QToolButton()
    b.setFixedSize(w,h)
    b.setCursor(Qt.PointingHandCursor)
    b.setToolTip(tip)
    b.setAccessibleName(tip)
    b.setFocusPolicy(Qt.NoFocus)
    if symbol:
        b.setIcon(icon(symbol, "#eaebfa" if dark else "#58617b"))
        b.setIconSize(QSize(sz,sz))
    if label:
        b.setText(label)
        b.setToolButtonStyle(Qt.ToolButtonTextOnly)
    b.clicked.connect(fn)
    return b


def exclude_capture(widget):
    # Keep our own UI out of subsequent screen captures, even on overlap.
    return ctypes.windll.user32.SetWindowDisplayAffinity(ctypes.c_void_p(int(widget.winId())), 0x11)


def constrain(widget, pos, geom):
    widget.move(max(geom.left(),min(pos.x(),geom.right()+1-widget.width())),
                max(geom.top(),min(pos.y(),geom.bottom()+1-widget.height())))


class Selection(QWidget):
    chosen = Signal(object,object)
    cancelled = Signal()

    def __init__(self, screen):
        super().__init__(None, Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool)
        self.setAttribute(Qt.WA_TranslucentBackground)
        self.setCursor(Qt.CrossCursor)
        self.monitor = screen
        self.setGeometry(screen.geometry())
        self.anchor = None
        self.box = QRect()
        self.setMouseTracking(True)

    def keyPressEvent(self,e):
        if e.key()==Qt.Key_Escape:
            self.cancelled.emit()

    def mousePressEvent(self,e):
        if e.button()==Qt.RightButton:
            self.cancelled.emit()
        elif e.button()==Qt.LeftButton:
            self.anchor=e.position().toPoint()
            self.update()

    def mouseMoveEvent(self,e):
        if self.anchor is not None:
            self.box=QRect(self.anchor, e.position().toPoint()).normalized().intersected(self.rect())
        self.update()

    def mouseReleaseEvent(self,e):
        if e.button()==Qt.LeftButton and self.anchor is not None:
            box=QRect(self.anchor,e.position().toPoint()).normalized().intersected(self.rect())
            self.anchor=None
            if box.width()>=45 and box.height()>=15:
                self.chosen.emit(self.monitor,box)
            self.box=QRect()
            self.update()

    def paintEvent(self,event):
        p=QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        p.fillRect(self.rect(),QColor(13,18,45,94))
        if self.anchor is not None:
            p.setCompositionMode(QPainter.CompositionMode_Source)
            p.fillRect(self.box,QColor(0,0,0,1))
            p.setCompositionMode(QPainter.CompositionMode_SourceOver)
            p.setPen(QPen(QColor("#92fff0"),2))
            p.drawRect(self.box)
            text=f"{self.box.width()} × {self.box.height()}   松开开始翻译"
            y=self.box.top()-51 if self.box.top()>=56 else self.box.bottom()+12
            y=max(6,min(y,self.height()-48))
            x=max(8,min(self.width()-248,self.box.left()))
            rect=QRectF(x,y,240,38)
        else:
            text="拖动框选英文区域     ·     滚动网页后自动翻译     ·     Esc 取消"
            rect=QRectF((self.width()-490)/2,38,490,46)
        p.setPen(Qt.NoPen)
        p.setBrush(QColor(22,24,54,240))
        p.drawRoundedRect(rect,12,12)
        p.setPen(Qt.white)
        p.setFont(font(15))
        p.drawText(rect,Qt.AlignCenter,text)
        p.end()


class DragWindow(QWidget):
    moved = Signal()
    def mousePressEvent(self,e):
        if e.button()==Qt.LeftButton:
            self._drag=e.globalPosition().toPoint()-self.pos()

    def mouseMoveEvent(self,e):
        if e.buttons() & Qt.LeftButton and getattr(self,"_drag",None) is not None:
            point=e.globalPosition().toPoint()
            screen=QApplication.screenAt(point)
            if screen:
                constrain(self,point-self._drag,screen.geometry())
                self.moved.emit()

    def mouseReleaseEvent(self,e):
        self._drag=None


class Meter(QWidget):
    def __init__(self):
        super().__init__()
        self.setFixedSize(27,21)
        self.value=0.0
        self.bars=[.10]*6
    def set_level(self,level):
        self.bars=self.bars[1:]+[min(1,max(.12,level**.5*2.7))]
        self.update()
    def paintEvent(self,e):
        p=QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        p.setPen(Qt.NoPen)
        p.setBrush(QColor("#62e0cb"))
        for i,b in enumerate(self.bars):
            h=3+13*b
            p.drawRoundedRect(QRectF(i*4.3+1,10.5-h/2,2.5,h),1.3,1.3)
        p.end()


class Floating(DragWindow):
    finish=Signal()
    pause=Signal()
    reselect=Signal()
    resized_text=Signal(int)
    bilingual=Signal()
    opacity_change=Signal()
    view_history=Signal()

    def __init__(self, web):
        super().__init__(None,Qt.FramelessWindowHint|Qt.Tool|Qt.WindowStaysOnTopHint)
        self.web=web
        self.setWindowTitle("译伴 · 网页翻译" if web else "译伴 · 实时字幕")
        self.setAttribute(Qt.WA_TranslucentBackground)
        self.setAttribute(Qt.WA_ShowWithoutActivating)
        self.setAttribute(Qt.WA_QuitOnClose,False)
        self.setStyleSheet("""
          QWidget {background:transparent;color:#f3f5ff;}
          QToolButton {border:0;border-radius:7px;font: bold 13px 'Microsoft YaHei UI';}
          QToolButton:hover {background:rgba(170,181,230,50);}
          QToolButton:pressed {background:#625ade;}
          QToolButton#end {background:rgba(255,123,148,30);color:#ffaeb4;}
          QToolButton#end:hover {background:#91384d;}
          QToolTip {background:#272c47;color:white;padding:5px;border:1px solid #4e5774;}
          QTextBrowser { border:0;selection-background-color:#5852db;}
          QScrollBar:vertical{background:transparent;width:7px;}
          QScrollBar::handle:vertical {background:#525974;border-radius:3px;min-height:28px;}
          QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}
          QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical{background:none;}
        """)
        self.opacity=80
        self.both=True
        self.px=25
        self.paused=False
        self.pairs=[]
        self.last_text=""
        self.follow=True
        self.toolbar=QWidget(self)
        bar=flow(QHBoxLayout,self.toolbar,(9,3,7,3),2)
        self.meter=Meter()
        if not web:
            bar.addWidget(self.meter)
        self.status=QLabel("网页翻译" if web else "准备中")
        self.status.setFont(font(12))
        self.status.setStyleSheet("color:#c1c7e5;padding:0 2px;")
        self.status.setAttribute(Qt.WA_TransparentForMouseEvents)
        bar.addWidget(self.status)
        bar.addStretch()
        self.pausebtn=tool("pause","暂停或继续  Ctrl + F10",self.pause.emit,True)
        bar.addWidget(self.pausebtn)
        if web:
            bar.addWidget(tool("area","重新框选  Ctrl + F9",self.reselect.emit,True))
        self.dual=tool(None,"切换中文或双语",self.bilingual.emit,True,"双语",42)
        bar.addWidget(self.dual)
        for label,n in [("A–",-2),("A+",2)]:
            bar.addWidget(tool(None,"调整字号",lambda _,d=n:self.resized_text.emit(d),True,label))
        if not web:
            bar.addWidget(tool("opacity","调整字幕底色深浅",self.opacity_change.emit,True))
        self.copybtn=tool("copy","复制译文",self.copy,True)
        bar.addWidget(self.copybtn)
        if not web:
            bar.addWidget(tool("history","本次记录",self.view_history.emit,True))
        end=tool("stop","停止翻译并返回  Ctrl + F11",self.finish.emit,True)
        end.setObjectName("end")
        bar.addWidget(end)
        self.setCursor(Qt.SizeAllCursor)
        if web:
            self.setMinimumSize(355,182)
            self.resize(430,480)
            body=flow(QVBoxLayout,self,(6,4,6,5),0)
            self.toolbar.setFixedHeight(40)
            body.addWidget(self.toolbar)
            line=QFrame()
            line.setFixedHeight(1)
            line.setStyleSheet("background:#393f59;margin:0 9px;")
            body.addWidget(line)
            self.reader=QTextBrowser()
            self.reader.setCursor(Qt.IBeamCursor)
            self.reader.setOpenExternalLinks(False)
            self.reader.setOpenLinks(False)
            self.reader.setStyleSheet("padding:6px 9px 0 9px;")
            self.reader.setWordWrapMode(QTextOption.WrapAtWordBoundaryOrAnywhere)
            body.addWidget(self.reader,1)
            footer=flow(QHBoxLayout,None,(12,0,0,0))
            self.info=QLabel("正在识别选区…")
            self.info.setFont(font(12))
            self.info.setStyleSheet("color:#a7b1d1;")
            self.info.setAttribute(Qt.WA_TransparentForMouseEvents)
            footer.addWidget(self.info,1)
            self.grip=QSizeGrip(self)
            self.grip.setFixedSize(19,20)
            footer.addWidget(self.grip)
            body.addLayout(footer)
        else:
            self.resize(800,157)
            self.line1=QLabel(self)
            self.line2=QLabel(self)
            self.line2.setStyleSheet("color:#dbe0f3;")
            for label in (self.line1,self.line2):
                label.setWordWrap(True)
                label.setAlignment(Qt.AlignCenter)
                label.setTextFormat(Qt.PlainText)
                label.setAttribute(Qt.WA_TransparentForMouseEvents)
            self.delay=QTimer(self)
            self.delay.setSingleShot(True)
            self.delay.timeout.connect(self.hide_bar)
            self.rest=QTimer(self)
            self.rest.setSingleShot(True)
            self.rest.timeout.connect(self.quiet)
            self.parked=False
            self.message("正在准备英文字幕…")

    def reveal(self):
        self.show()
        if self.web:
            self.protected=bool(exclude_capture(self))
        else:
            self.delay.start(4000)
        self.raise_()

    def hide_bar(self):
        if not self.web and not self.paused and not self.underMouse():
            self.toolbar.hide()
            self.update()

    def enterEvent(self,event):
        if not self.web:
            self.delay.stop()
            self.toolbar.show()
            self.update()

    def leaveEvent(self,event):
        if not self.web:
            self.delay.start(450)

    def wheelEvent(self,e):
        if not self.web:
            self.resized_text.emit(2 if e.angleDelta().y()>0 else -2)

    def closeEvent(self,event):
        event.ignore()
        self.finish.emit()

    def keyPressEvent(self,e):
        if e.key()==Qt.Key_Escape:
            self.finish.emit()

    def copy(self):
        if self.last_text:
            QApplication.clipboard().setText(self.last_text)
            self.copybtn.setIcon(icon("check","#71e9ca"))
            QTimer.singleShot(1100, self, lambda:self.copybtn.setIcon(icon("copy","#eaebfa")))

    def set_paused(self,value):
        self.paused=value
        self.status.setText("已暂停" if value else ("网页翻译" if self.web else "听取中"))
        self.pausebtn.setIcon(icon("play" if value else "pause","#eaebfa"))
        self.toolbar.show()
        if self.web:
            self.info.setText("已暂停，保留当前内容" if value else "选区变化时自动更新")
        else:
            self.rest.stop()
            if not value:
                self.delay.start(2400)
                self.message("等待英文语音…")
        self.update()

    def present(self, px, both, opacity):
        self.px=px
        self.both=both
        self.opacity=opacity
        self.dual.setText("双语" if both else "中文")
        if self.web:
            if self.pairs:
                self.show_reading(self.pairs, True, preserve=True)
        else:
            self.arrange()
        self.update()

    def show_reading(self, pairs, complete, preserve=False):
        self.pairs=pairs
        self.last_text="\n".join(zh for _,zh in pairs)
        layout=[]
        for en,zh in pairs:
            layout.append(f'<p style="font-size:{self.px}px;color:#ffffff;margin:8px 0 4px;">{html.escape(zh)}</p>')
            if self.both:
                layout.append(f'<p style="font-size:{max(13,self.px-3)}px;color:#b5bedc;margin:3px 0 16px;">{html.escape(en)}</p>')
        if not layout:
            layout=['<p style="color:#cbd3e9;font-size:16px;">暂时没读到英文。<br><br>请把英文移入选区，或点击上方的框选图标重选。</p>']
        bar=self.reader.verticalScrollBar()
        pos=bar.value() if preserve else 0
        self.reader.setHtml("".join(layout))
        bar.setValue(pos)
        if not self.paused:
            self.info.setText(("选区变化时自动更新" if complete else "正在翻译…") + "     ·     拖动顶栏移动")

    def message(self,text):
        self.line1.setText(text)
        self.line2.clear()
        self.last_text=""
        self.arrange()

    def quiet(self):
        if not self.paused:
            self.message("等待英文语音…")
            self.status.setText("听取中")

    def show_caption(self,en,zh,final):
        self.status.setText("听取中" if final else "实时翻译")
        self.line1.setText(zh)
        self.line2.setText(en)
        self.last_text=zh
        self.rest.start(7200 if final else 5300)
        self.arrange()

    def arrange(self):
        # Grow upwards, keeping a stable baseline while a sentence develops.
        width=self.width()
        cn,en=self.line1,self.line2
        cn.setFont(font(self.px if self.last_text else 18,600 if self.last_text else 500))
        en.setFont(font(max(14,round(self.px*.67)),400,"Segoe UI"))
        # Leave the player controls accessible on either side of short subtitles.
        natural=max(cn.fontMetrics().horizontalAdvance(cn.text()),
                    en.fontMetrics().horizontalAdvance(en.text()) if self.both else 0)
        self.bubble_width=min(width,max(210,natural+58))
        text_w=width-44
        h1=cn.heightForWidth(text_w)+4
        h2=en.heightForWidth(text_w)+4 if self.both and en.text() else 0
        h=h1+h2+67
        old=self.y()+self.height()
        self.resize(width,h)
        if self.parked:
            self.move(self.x(),max(self.screen().geometry().top(),old-h))
        self.toolbar.setGeometry((width-490)//2,0,490,38)
        cn.setGeometry(22,55,text_w,h1)
        en.setVisible(bool(h2))
        en.setGeometry(22,55+h1,text_w,h2)
        self.update()

    def paintEvent(self,event):
        p=QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        p.setPen(Qt.NoPen)
        if self.web:
            p.setPen(QPen(QColor("#454d68"),1))
            p.setBrush(QColor(24,29,49,249))
            p.drawRoundedRect(QRectF(self.rect()).adjusted(.6,.6,-.6,-.6),16,16)
            p.setPen(QPen(QColor("#7280a4"),1.5))
            for i in (5,10):
                p.drawLine(self.width()-12-i,self.height()-12,self.width()-12,self.height()-12-i)
        else:
            if self.toolbar.isVisible():
                p.setBrush(QColor(19,24,45,242))
                p.drawRoundedRect(QRectF(self.toolbar.geometry()),12,12)
            p.setBrush(QColor(13,17,34,round(2.55*self.opacity)))
            bw=self.bubble_width
            p.drawRoundedRect(QRectF((self.width()-bw)/2,43,bw,self.height()-43),14,14)
        p.end()
