#include "local_llm.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTcpSocket>

namespace yiban {
LocalLlmServer::~LocalLlmServer(){ stop(); }

QString LocalLlmServer::findExecutable(){
    const QString base=QCoreApplication::applicationDirPath();
    for(const QString& rel:{QString("llm/llama-server.exe"),QString("../llm/llama-server.exe"),QString("../../.deps/llm/llama-server.exe")}){
        QFileInfo fi(QDir(base).filePath(rel));
        if(fi.isFile()) return QDir::toNativeSeparators(fi.absoluteFilePath());
    }
    return {};
}
QString LocalLlmServer::findModel(){
    const QString base=QCoreApplication::applicationDirPath();
    for(const QString& rel:{QString("llm"),QString("../llm"),QString("../../.deps/llm")}){
        QDir d(QDir(base).filePath(rel));
        if(!d.exists()) continue;
        // Prefer Qwen2.5-3B Q4_K_M if multiple GGUFs exist; fall back to first .gguf found.
        auto files=d.entryInfoList({"*.gguf"},QDir::Files,QDir::Size|QDir::Reversed);
        if(!files.isEmpty()) return QDir::toNativeSeparators(files.first().absoluteFilePath());
    }
    return {};
}
bool LocalLlmServer::available(){
    return !findExecutable().isEmpty() && !findModel().isEmpty();
}
bool LocalLlmServer::probeReady(){
    if(!process) { readyFlag.store(false,std::memory_order_relaxed); return false; }
    QTcpSocket s;
    s.connectToHost("127.0.0.1",activePort);
    const bool ok=s.waitForConnected(120);
    s.disconnectFromHost();
    readyFlag.store(ok,std::memory_order_relaxed);
    return ok;
}
bool LocalLlmServer::start(quint16 p){
    if(process) return true;
    const QString exe=findExecutable();
    const QString model=findModel();
    if(exe.isEmpty() || model.isEmpty()) return false;
    activePort=p;
    activeModel=QFileInfo(model).fileName();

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
