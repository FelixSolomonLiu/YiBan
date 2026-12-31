#include "local_llm.h"
#include "online.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QTcpSocket>
#include <chrono>

namespace yiban {
LocalLlmServer::~LocalLlmServer(){ stop(); }

namespace {
QDir locateLlmDir(){
    const QString base=QCoreApplication::applicationDirPath();
    for(const QString& rel:{QString("llm"),QString("../llm"),QString("../../.deps/llm")}){
        QDir d(QDir(base).filePath(rel));
        if(!d.exists()) continue;
        QFileInfo exe(d.filePath("llama-server.exe"));
        auto models=d.entryInfoList({"*.gguf"},QDir::Files,QDir::Size|QDir::Reversed);
        if(exe.isFile() && !models.isEmpty()) return d;
    }
    return QDir(QString());
}
}

QStringList LocalLlmServer::availableModels(){
    QDir d=locateLlmDir();
    if(d.path().isEmpty()) return {};
    QStringList out;
    for(const auto& fi:d.entryInfoList({"*.gguf"},QDir::Files,QDir::Size|QDir::Reversed))
        out<<fi.fileName();
    return out;
}

std::pair<QString,QString> LocalLlmServer::locatePair(const QString& preferred){
    QDir d=locateLlmDir();
    if(d.path().isEmpty()) return {};
    QFileInfo exe(d.filePath("llama-server.exe"));
    auto models=d.entryInfoList({"*.gguf"},QDir::Files,QDir::Size|QDir::Reversed);
    if(!exe.isFile() || models.isEmpty()) return {};
    QFileInfo chosen=models.first();
    if(!preferred.isEmpty()){
        for(const auto& fi:models){
            if(fi.fileName().compare(preferred,Qt::CaseInsensitive)==0){chosen=fi;break;}
        }
    }
    return {QDir::toNativeSeparators(exe.absoluteFilePath()),
            QDir::toNativeSeparators(chosen.absoluteFilePath())};
}
QString LocalLlmServer::findExecutable(){ return locatePair().first; }
QString LocalLlmServer::findModel(const QString& preferred){ return locatePair(preferred).second; }
bool LocalLlmServer::available(){
    auto pair=locatePair();
    return !pair.first.isEmpty() && !pair.second.isEmpty();
}
void LocalLlmServer::setPreferredModel(const QString& fileName){
    std::lock_guard g(procLock);
    preferredModel=fileName;
}
QString LocalLlmServer::getPreferredModel() const {
    std::lock_guard g(procLock);
    return preferredModel;
}
QString LocalLlmServer::modelName() const {
    std::lock_guard g(procLock);
    return activeModel;
}
void LocalLlmServer::cleanupIfExited() const {
    if(process && WaitForSingleObject(process,0)!=WAIT_TIMEOUT){
        const_cast<LocalLlmServer*>(this)->readyFlag.store(false,std::memory_order_relaxed);
        const_cast<LocalLlmServer*>(this)->warmedFlag.store(false,std::memory_order_relaxed);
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
    bool ok=false;
    if(s.waitForConnected(120)){
        // llama-server opens TCP before the .gguf finishes loading (returns 503 Loading model).
        // Verify HTTP 200 on /health so callers never see a premature ready signal.
        s.write("GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        s.flush();
        if(s.waitForReadyRead(200)){
            const QByteArray resp=s.readAll();
            ok=resp.startsWith("HTTP/1.1 200") || resp.startsWith("HTTP/1.0 200");
        }
        s.disconnectFromHost();
    }
    readyFlag.store(ok,std::memory_order_relaxed);
    return ok;
}
void LocalLlmServer::touchActivity(){
    lastActivityMs.store(QDateTime::currentMSecsSinceEpoch(),std::memory_order_relaxed);
}
void LocalLlmServer::stopProcessLocked(){
    readyFlag.store(false,std::memory_order_relaxed);
    warmedFlag.store(false,std::memory_order_relaxed);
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
void LocalLlmServer::startMonitor(){
    monitor=std::jthread([this](std::stop_token st){
        while(!st.stop_requested()){
            const bool alive=isRunning();
            if(!alive){
                readyFlag.store(false,std::memory_order_relaxed);
                break;
            }
            const qint64 last=lastActivityMs.load(std::memory_order_relaxed);
            if(last>0 && (QDateTime::currentMSecsSinceEpoch()-last)>=idleSleepMs){
                std::lock_guard g(procLock);
                stopProcessLocked();
                break;
            }
            if(!inBackoff()){
                const bool ok=probeReady();
                if(ok && !warmedFlag.load(std::memory_order_relaxed)){
                    OnlineConfig cfg;
                    cfg.enabled=true;
                    cfg.baseUrl=endpointUrl();
                    cfg.model=modelName();
                    if(warmupOnline(cfg,10000))
                        warmedFlag.store(true,std::memory_order_relaxed);
                }
            }
            for(int i=0;i<12 && !st.stop_requested();++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
}
bool LocalLlmServer::start(quint16 p){
    stop();
    std::lock_guard g(procLock);
    cleanupIfExited();
    if(process) return true;
    auto pair=locatePair(preferredModel);
    if(pair.first.isEmpty() || pair.second.isEmpty()) return false;
    const QString exe=pair.first;
    const QString model=pair.second;
    activePort=p;
    activeModel=QFileInfo(model).fileName();
    backoffUntilMs.store(0,std::memory_order_relaxed);
    warmedFlag.store(false,std::memory_order_relaxed);
    lastActivityMs.store(QDateTime::currentMSecsSinceEpoch(),std::memory_order_relaxed);

    if(!job){
        job=CreateJobObjectW(nullptr,nullptr);
        if(job){
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(job,JobObjectExtendedLimitInformation,&info,sizeof(info));
        }
    }

    // Bind strictly to localhost, offload all layers to Vulkan GPU, quantize KV cache to q8_0 & reuse shared prefix.
    QString cmd=QString("\"%1\" -m \"%2\" --host 127.0.0.1 --port %3 -ngl 99 -c 1024 -np 1 -fa auto -ctk q8_0 -ctv q8_0 --cache-reuse 64 --no-webui --log-disable")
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
    startMonitor();
    return true;
}
void LocalLlmServer::stop(){
    monitor.request_stop();
    if(monitor.joinable()) monitor.join();
    std::lock_guard g(procLock);
    stopProcessLocked();
}
}
