#include "local_llm.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QTcpSocket>

namespace yiban {
LocalLlmServer::~LocalLlmServer(){ stop(); }

std::pair<QString,QString> LocalLlmServer::locatePair(){
    const QString base=QCoreApplication::applicationDirPath();
    for(const QString& rel:{QString("llm"),QString("../llm"),QString("../../.deps/llm")}){
        QDir d(QDir(base).filePath(rel));
        if(!d.exists()) continue;
        QFileInfo exe(d.filePath("llama-server.exe"));
        auto models=d.entryInfoList({"*.gguf"},QDir::Files,QDir::Size|QDir::Reversed);
        if(exe.isFile() && !models.isEmpty()){
            return {QDir::toNativeSeparators(exe.absoluteFilePath()),
                    QDir::toNativeSeparators(models.first().absoluteFilePath())};
        }
    }
    return {};
}
QString LocalLlmServer::findExecutable(){ return locatePair().first; }
QString LocalLlmServer::findModel(){ return locatePair().second; }
bool LocalLlmServer::available(){
    auto pair=locatePair();
    return !pair.first.isEmpty() && !pair.second.isEmpty();
}
void LocalLlmServer::cleanupIfExited() const {
    if(process && WaitForSingleObject(process,0)!=WAIT_TIMEOUT){
        const_cast<LocalLlmServer*>(this)->readyFlag.store(false,std::memory_order_relaxed);
        CloseHandle(process);
        const_cast<LocalLlmServer*>(this)->process=nullptr;
    }
}
bool LocalLlmServer::isRunning() const {
    std::lock_guard g(procLock);
    cleanupIfExited();
    return process!=nullptr;
}
void LocalLlmServer::markFailed(){
    readyFlag.store(false,std::memory_order_relaxed);
    backoffUntilMs.store(QDateTime::currentMSecsSinceEpoch()+5000,std::memory_order_relaxed);
}
bool LocalLlmServer::inBackoff() const {
    return QDateTime::currentMSecsSinceEpoch()<backoffUntilMs.load(std::memory_order_relaxed);
}
bool LocalLlmServer::probeReady(){
    quint16 p=0;
    {
        std::lock_guard g(procLock);
        cleanupIfExited();
        if(!process || inBackoff()){
            readyFlag.store(false,std::memory_order_relaxed);
            return false;
        }
        p=activePort;
    }
    QTcpSocket s;
    s.connectToHost("127.0.0.1",p);
    const bool ok=s.waitForConnected(120);
    s.disconnectFromHost();
    readyFlag.store(ok,std::memory_order_relaxed);
    return ok;
}
bool LocalLlmServer::start(quint16 p){
    std::lock_guard g(procLock);
    cleanupIfExited();
    if(process) return true;
    auto pair=locatePair();
    if(pair.first.isEmpty() || pair.second.isEmpty()) return false;
    const QString exe=pair.first;
    const QString model=pair.second;
    activePort=p;
    activeModel=QFileInfo(model).fileName();
    backoffUntilMs.store(0,std::memory_order_relaxed);

    if(!job){
        job=CreateJobObjectW(nullptr,nullptr);
        if(job){
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(job,JobObjectExtendedLimitInformation,&info,sizeof(info));
        }
    }

    // Bind strictly to localhost, offload all layers to Vulkan GPU, compact 512 context & 1 slot keeps VRAM lean alongside Whisper.
    QString cmd=QString("\"%1\" -m \"%2\" --host 127.0.0.1 --port %3 -ngl 99 -c 512 -np 1 --no-webui --log-disable")
        .arg(exe,model).arg(activePort);
    std::wstring cmdBuf=cmd.toStdWString();
    std::wstring workDir=QFileInfo(exe).absolutePath().toStdWString();
    STARTUPINFOW si{};
    si.cb=sizeof(si);
    si.dwFlags=STARTF_USESHOWWINDOW;
    si.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION pi{};
    if(!CreateProcessW(nullptr,cmdBuf.data(),nullptr,nullptr,FALSE,
                       CREATE_NO_WINDOW|CREATE_NEW_PROCESS_GROUP,nullptr,workDir.c_str(),&si,&pi)){
        return false;
    }
    if(job) AssignProcessToJobObject(job,pi.hProcess);
    CloseHandle(pi.hThread);
    process=pi.hProcess;
    readyFlag.store(false,std::memory_order_relaxed);
    return true;
}
void LocalLlmServer::stop(){
    std::lock_guard g(procLock);
    readyFlag.store(false,std::memory_order_relaxed);
    if(process){
        TerminateProcess(process,0);
        WaitForSingleObject(process,1500);
        CloseHandle(process);
        process=nullptr;
    }
    if(job){
        CloseHandle(job);
        job=nullptr;
    }
}
}
