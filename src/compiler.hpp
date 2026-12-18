#pragma once
#include <deque>
#include <functional>
#include <memory>
#include <thread>
#include "buffers/api.hpp"

inline thread_local bool busy=false;
// Workers own only bytecode, source settings, and a completion flag.
// Device objects and the install callbacks stay on the render thread.
class Compiler {
    std::mutex mutex;
    std::deque<std::function<void()>> jobs;
    bool running=false;
    void drain(){
        busy=true;
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        for(;;){
            std::function<void()> task;
            {
                std::lock_guard guard(mutex);
                if(jobs.empty()){running=false;return;}
                task=std::move(jobs.front());
                jobs.pop_front();
            }
            task();
        }
    }
public:
    bool submit(std::function<void()> task){
        std::lock_guard guard(mutex);
        jobs.push_back(std::move(task));
        if(!running){
            try{std::thread([this]{drain();}).detach();}
            catch(...){jobs.pop_back();return false;}
            running=true;
        }
        return true;
    }
};
enum class Progress { cold, pending, ready, failed };
struct CompileJob {
    std::atomic<Progress> phase{Progress::cold};
    bool done() const {return phase.load(std::memory_order_acquire)==Progress::ready;}
};
struct Bytecode {
    using Blob=Ref<ID3DBlob>;
    Blob triangle,originV,originG,tracker,packedTracker,shade,cut,sky,disc,retain;
    Blob record[6],receive[6],cast[4];
    Blob markVS,markPS,meshVS,meshGS;
    Blob matrices,scene,ms,surface,aux;
    BufferShaders companion;
    bool packed=false;
    std::atomic<Progress> result{Progress::pending};
    DWORD compilerThread=0;
};
struct Upload {
    CompileJob* job;
    std::shared_ptr<Bytecode> code;
    std::function<bool(Bytecode&)> install;
};
