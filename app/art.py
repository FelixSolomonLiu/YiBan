"""Vector icons and landscape drawn at the current display scale."""
import math
import random
from functools import lru_cache

from PySide6.QtCore import Qt, QPointF, QRectF, QSize, QByteArray
from PySide6.QtGui import (QPainter, QPainterPath, QBrush, QLinearGradient, QPen, QColor,
                           QPixmap, QIcon, QFont, QPolygonF, QRadialGradient)
from PySide6.QtSvg import QSvgRenderer
from PySide6.QtWidgets import QWidget

BLUE = "#5852db"
INK = "#1b223c"
MUTED = "#66708b"

SHAPES = {
    "video": '<rect x="2.2" y="4" width="19.6" height="16" rx="3"/><path d="m10 8.7 5 3.3-5 3.3z" fill="currentColor"/>',
    "area": '<path d="M8 3H5a2 2 0 0 0-2 2v3m13-5h3a2 2 0 0 1 2 2v3M3 16v3a2 2 0 0 0 2 2h3m8 0h3a2 2 0 0 0 2-2v-3M7 9h10m-10 4h10m-10 4h5"/>',
    "text": '<path d="M3 6V4h13v2M9.5 4v15m-3 0h6M15 12v-1h7v1m-3.5-1v9"/>',
    "shield": '<path d="M12 2 3.8 5v6c0 5.4 3.8 8.8 8.2 11 4.4-2.2 8.2-5.6 8.2-11V5zM8.6 11.7l2.3 2.3 4.7-5"/>',
    "history": '<path d="M3.2 10a9 9 0 1 1 .8 6M3 4.5V10h5.4M12 7v5l3 2"/>',
    "help": '<circle cx="12" cy="12" r="9.5"/><path d="M9.2 9a2.8 2.8 0 0 1 5.6.4c0 2-2.8 2.1-2.8 4.2M12 17v.25"/>',
    "close": '<path d="m5.5 5.5 13 13m-13 0 13-13"/>',
    "min": '<path d="M4.5 12h15"/>',
    "minus": '<path d="M5.5 12h13"/>',
    "plus": '<path d="M5.5 12h13M12 5.5v13"/>',
    "arrow": '<path d="M3 12h18m-6-6 6 6-6 6"/>',
    "back": '<path d="M21 12H3m6-6-6 6 6 6"/>',
    "down": '<path d="m6 9 6 6 6-6"/>',
    "play": '<path fill="currentColor" d="M6 5.3Q6 3 8 4.2L19.3 11Q21 12 19.3 13L8 19.8Q6 21 6 18.7Z"/>',
    "pause": '<rect x="6" y="5" width="3" height="14" rx="1" fill="currentColor"/><rect x="15" y="5" width="3" height="14" rx="1" fill="currentColor"/>',
    "stop": '<rect x="5.5" y="5.5" width="13" height="13" rx="2" fill="currentColor"/>',
    "sound": '<path d="M3 9v6h4l5 4V5L7 9zm13-.7a5 5 0 0 1 0 7.4m3-10.5a9 9 0 0 1 0 13.6"/>',
    "cc": '<rect x="2" y="4.5" width="20" height="15" rx="3"/><path d="M6 10h5m3 0h4M6 14h2m3 0h7"/>',
    "copy": '<rect x="8.5" y="8.5" width="12.5" height="12.5" rx="2.3"/><path d="M15 5.5v-1a2 2 0 0 0-2-2H5a2.5 2.5 0 0 0-2.5 2.5v8a2.5 2.5 0 0 0 2.5 2.5h.5"/>',
    "speed": '<path d="M4.2 18a9 9 0 1 1 15.6 0H4.2zm8-5 4.5-4.5M5 11h1m2-4 .5.7m3.5-2V7m6 4h1"/><circle cx="12" cy="13" r="1.1"/>',
    "check": '<path d="m4 13 5 5L20 6"/>',
    "layers": '<path d="m12 3 10 5.2-10 5.2L2 8.2zm-10 9.5 10 5.2 10-5.2M2 17l10 5 10-5"/>',
    "paste": '<path d="M8 5H5.5a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h13a2 2 0 0 0 2-2V7a2 2 0 0 0-2-2H16M8 11h8M8 15h6"/><rect x="8" y="2.5" width="8" height="5" rx="1.5"/>',
    "move": '<path d="M12 2v20M2 12h20M9 5l3-3 3 3M9 19l3 3 3-3M5 9l-3 3 3 3m14-6 3 3-3 3"/>',
    "trash": '<path d="M3 6h18m-15 0 1 14h10l1-14M9 6V3h6v3m-5 4v6m4-6v6"/>',
    "float": '<rect x="2.5" y="4" width="19" height="16" rx="3"/><rect x="10.5" y="11" width="8" height="5.5" rx="1"/>',
    "opacity": '<circle cx="12" cy="12" r="9"/><path d="M12 3v18a9 9 0 0 0 0-18" fill="currentColor"/>',
}


@lru_cache(None)
def icon(name, color=MUTED):
    body = SHAPES[name].replace("currentColor", color)
    doc = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" width="24" height="24" '
           f'fill="none" stroke="{color}" stroke-width="1.85" stroke-linejoin="round" stroke-linecap="round">{body}</svg>')
    pm = QPixmap(64, 64)
    pm.fill(Qt.transparent)
    painter = QPainter(pm)
    QSvgRenderer(QByteArray(doc.encode())).render(painter)
    painter.end()
    return QIcon(pm)


def font(px, weight=500, family="Microsoft YaHei UI"):
    f = QFont(family)
    f.setPixelSize(px)
    f.setWeight(QFont.Weight(weight))
    return f


def brand(size):
    pm = QPixmap(size, size)
    pm.fill(Qt.transparent)
    p = QPainter(pm)
    p.setRenderHint(QPainter.Antialiasing)
    p.scale(size/64, size/64)
    p.setPen(Qt.NoPen)
    gradient = QLinearGradient(8, 1, 52, 64)
    gradient.setColorAt(0, QColor("#8474ff"))
    gradient.setColorAt(.58, QColor("#5b51df"))
    gradient.setColorAt(1, QColor("#3935b8"))
    p.setBrush(gradient)
    p.drawRoundedRect(QRectF(1,1,62,62),17,17)
    path = QPainterPath()
    path.moveTo(16,23)
    path.cubicTo(16,17,21,13,27,13)
    path.lineTo(40,13)
    path.cubicTo(47,13,51,17,51,24)
    path.lineTo(51,34)
    path.cubicTo(51,41,47,45,40,45)
    path.lineTo(32,45)
    path.lineTo(21,53)
    path.lineTo(21,44)
    path.quadTo(13,41,13,33)
    path.lineTo(13,24)
    path.quadTo(13,14,25,13)
    path.closeSubpath()
    path.setFillRule(Qt.WindingFill)
    p.setBrush(Qt.white)
    p.drawPath(path)
    p.setBrush(QColor("#5b51df"))
    for i,h in enumerate([8,15,23,13,7]):
        p.drawRoundedRect(QRectF(18+i*6,29-h/2,4,h),2,2)
    p.setBrush(QColor("#5be2d1"))
    p.drawEllipse(QPointF(49,45),6.3,6.3)
    p.end()
    return pm


def _ridge(p, points, shade, rng, noise=2):
    pts = []
    for (x1,y1),(x2,y2) in zip(points, points[1:]):
        for x in range(x1, x2, 2):
            y = y1+(x-x1)*(y2-y1)/(x2-x1)+rng.uniform(-noise, noise)
            pts.append(QPointF(x,y))
    pts += [QPointF(606,210),QPointF(-8,210)]
    p.setBrush(QColor(shade))
    p.drawPolygon(QPolygonF(pts))


def landscape(p):
    rng = random.Random(284)
    p.setPen(Qt.NoPen)
    sky = QLinearGradient(80,-10,100,138)
    for pos, col in [(0,"#515099"),(.42,"#8984ce"),(.73,"#d39ac0"),(1,"#ffd2ac")]:
        sky.setColorAt(pos,QColor(col))
    p.fillRect(0,0,600,210,sky)
    glow = QRadialGradient(427,85,192)
    glow.setColorAt(0,QColor(255,218,161,180))
    glow.setColorAt(1,QColor(255,186,156,0))
    p.fillRect(0,0,600,170,glow)
    for _ in range(86):
        p.setBrush(QColor(255,248,232,rng.randrange(40,210)))
        s=rng.uniform(.3,.95)
        p.drawEllipse(QPointF(rng.randrange(600),rng.randrange(62)),s,s)
    p.setBrush(QColor("#fff6d5"))
    p.drawEllipse(QPointF(425,67),20,20)
    for _ in range(29):
        p.setBrush(QColor(255,205,195,rng.randrange(18,70)))
        p.drawEllipse(QPointF(rng.randrange(600),rng.randrange(53,115)),rng.randrange(14,74),rng.uniform(.4,1.5))
    p.setPen(QPen(QColor("#454472"),1.35,Qt.SolidLine,Qt.RoundCap))
    for x,y,k in [(287,44,6),(308,38,4),(318,48,3),(275,52,3)]:
        p.drawLine(QPointF(x-k,y-2),QPointF(x,y))
        p.drawLine(QPointF(x,y),QPointF(x+k,y-3))
    p.setPen(Qt.NoPen)
    _ridge(p,[(-5,58),(52,72),(87,67),(183,108),(258,89),(303,106),(361,87),(388,98),(458,83),(498,99),(605,42)],"#9983b2",rng)
    _ridge(p,[(-5,50),(55,69),(105,72),(147,98),(224,119),(279,108),(354,122),(459,101),(539,74),(605,62)],"#6664a0",rng)
    _ridge(p,[(-5,69),(73,82),(131,112),(192,118),(236,128),(295,137),(474,117),(545,90),(605,89)],"#484d88",rng)
    lake = QLinearGradient(0,126,0,210)
    lake.setColorAt(0,QColor("#d49cbc"))
    lake.setColorAt(.45,QColor("#72699f"))
    lake.setColorAt(1,QColor("#2b3463"))
    p.fillRect(0,128,600,85,lake)
    for _ in range(200):
        y=rng.randrange(128,210)
        x=rng.randrange(600)
        p.fillRect(x,y,rng.randrange(3,38),1,QColor(255,224,197,rng.randrange(12,90) if abs(x-415)<45 else rng.randrange(10,45)))
    def pine(x,y,h,shade):
        p.setBrush(QColor(shade))
        path=QPainterPath()
        path.moveTo(x,y-h)
        for sign in (1,-1):
            for n in range(1,7):
                path.lineTo(x+sign*h*.024*n,y-h+h*n/6)
                path.lineTo(x+sign*h*.011*n,y-h+h*(n-.5)/6)
            path.lineTo(x,y)
            path.lineTo(x,y-h)
        path.setFillRule(Qt.WindingFill)
        p.drawPath(path)
    for side in (0,1):
        p.save()
        if side:
            p.translate(600,0)
            p.scale(-1,1)
        p.setBrush(QColor("#303861"))
        p.drawPolygon(QPolygonF([QPointF(0,88),QPointF(180,132),QPointF(218,136),QPointF(0,147)]))
        for x in range(-5,180,2):
            pine(x,96+x*.23,rng.uniform(4,28)*(1-x/205),"#303861")
        p.setBrush(QColor("#192747"))
        p.drawPolygon(QPolygonF([QPointF(0,135),QPointF(159,194),QPointF(210,210),QPointF(0,210)]))
        for i in range(70):
            x=rng.randrange(-8,166)
            pine(x,149+x*.37,rng.uniform(20,92)*(1-x/186),"#192747")
        p.restore()


class Preview(QWidget):
    def __init__(self):
        super().__init__()
        self.setFixedHeight(183)
        self.mode = 0
        self.both = True
        self.size_px = 26
        self.opacity = 80
        self.bg = None

    def paintEvent(self, event):
        p=QPainter(self)
        p.setRenderHints(QPainter.Antialiasing | QPainter.TextAntialiasing)
        clip=QPainterPath()
        clip.addRoundedRect(QRectF(self.rect()),16,16)
        p.setClipPath(clip)
        if not self.bg:
            self.bg=QPixmap(1200,420)
            canvas=QPainter(self.bg)
            canvas.setRenderHint(QPainter.Antialiasing)
            canvas.scale(2,2)
            landscape(canvas)
            canvas.end()
        p.setRenderHint(QPainter.SmoothPixmapTransform)
        p.drawPixmap(self.rect(),self.bg)
        p.setPen(Qt.NoPen)
        p.setBrush(QColor(19,20,51,104))
        p.drawRoundedRect(QRectF(14,13,79,25),12,12)
        p.setFont(font(12))
        p.setPen(Qt.white)
        p.drawText(QRectF(14,13,79,25),Qt.AlignCenter,"字幕预览")
        cn="夜幕降临，湖面渐渐平静。"
        en="As night falls, the lake grows still."
        px=int(19+(self.size_px-26)*.42)
        p.setFont(font(px,600))
        w=max(p.fontMetrics().horizontalAdvance(cn)+44,282)
        h=px+24+(20 if self.both else 0)
        rect=QRectF((self.width()-w)/2,self.height()-h-15,w,h)
        p.setPen(Qt.NoPen)
        p.setBrush(QColor(13,17,34,int(self.opacity*2.55)))
        p.drawRoundedRect(rect,10,10)
        p.setPen(Qt.white)
        p.drawText(rect.adjusted(0,0,0,-19 if self.both else 0),Qt.AlignCenter,cn)
        if self.both:
            p.setPen(QColor("#e3e5f6"))
            p.setFont(font(14,400,"Segoe UI"))
            p.drawText(rect.adjusted(0,h-31,0,-8),Qt.AlignCenter,en)
        p.end()
