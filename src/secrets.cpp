#include "secrets.h"
#include <QByteArray>
#include <QKeySequence>
#include <windows.h>
#include <wincrypt.h>

namespace yiban {
QString protectSecret(const QString& plain){
    if(plain.isEmpty()) return {};
    const QByteArray raw=plain.toUtf8();
    DATA_BLOB in{};
    in.pbData=reinterpret_cast<BYTE*>(const_cast<char*>(raw.data()));
    in.cbData=DWORD(raw.size());
    DATA_BLOB out{};
    if(!CryptProtectData(&in,L"YiBan API Key",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))
        return {};
    const QByteArray enc(reinterpret_cast<const char*>(out.pbData),int(out.cbData));
    LocalFree(out.pbData);
    return QString("dpapi:")+QString::fromLatin1(enc.toBase64());
}

QString unprotectSecret(const QString& stored){
    if(stored.isEmpty()) return {};
    if(!stored.startsWith("dpapi:")) return stored;
    const QByteArray enc=QByteArray::fromBase64(stored.mid(6).toLatin1());
    if(enc.isEmpty()) return {};
    DATA_BLOB in{};
    in.pbData=reinterpret_cast<BYTE*>(const_cast<char*>(enc.data()));
    in.cbData=DWORD(enc.size());
    DATA_BLOB out{};
    if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))
        return {};
    const QString plain=QString::fromUtf8(reinterpret_cast<const char*>(out.pbData),int(out.cbData));
    LocalFree(out.pbData);
    return plain;
}

bool parseHotkey(const QString& seq, unsigned& mods, unsigned& vk){
    mods=MOD_NOREPEAT;
    vk=0;
    const QKeySequence ks=QKeySequence::fromString(seq.trimmed(),QKeySequence::PortableText);
    if(ks.isEmpty()) return false;
    const QKeyCombination combo=ks[0];
    const auto m=combo.keyboardModifiers();
    if(m & Qt::ControlModifier) mods|=MOD_CONTROL;
    if(m & Qt::AltModifier) mods|=MOD_ALT;
    if(m & Qt::ShiftModifier) mods|=MOD_SHIFT;
    if(m & Qt::MetaModifier) mods|=MOD_WIN;
    const Qt::Key key=combo.key();
    if(key>=Qt::Key_F1 && key<=Qt::Key_F24) vk=VK_F1+unsigned(key-Qt::Key_F1);
    else if(key>=Qt::Key_A && key<=Qt::Key_Z) vk=unsigned('A'+(key-Qt::Key_A));
    else if(key>=Qt::Key_0 && key<=Qt::Key_9) vk=unsigned('0'+(key-Qt::Key_0));
    else if(key==Qt::Key_Space) vk=VK_SPACE;
    else if(key==Qt::Key_Insert) vk=VK_INSERT;
    else if(key==Qt::Key_Delete) vk=VK_DELETE;
    else if(key==Qt::Key_Home) vk=VK_HOME;
    else if(key==Qt::Key_End) vk=VK_END;
    else if(key==Qt::Key_PageUp) vk=VK_PRIOR;
    else if(key==Qt::Key_PageDown) vk=VK_NEXT;
    else if(key==Qt::Key_Up) vk=VK_UP;
    else if(key==Qt::Key_Down) vk=VK_DOWN;
    else if(key==Qt::Key_Left) vk=VK_LEFT;
    else if(key==Qt::Key_Right) vk=VK_RIGHT;
    else return false;
    // Require at least one modifier unless it's a high function key (F1..F24) to avoid hijacking typing.
    if((mods & (MOD_CONTROL|MOD_ALT|MOD_SHIFT|MOD_WIN))==0 && !(key>=Qt::Key_F1 && key<=Qt::Key_F24))
        return false;
    return true;
}

QString formatHotkeyDisplay(const QString& seq){
    QString s=seq.trimmed();
    if(s.isEmpty()) return {};
    s.replace("+"," + ");
    return s;
}
}
