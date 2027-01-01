// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

class NWEmulationThread {
public:
    NWEmulationThread(const char *name,qos_class_t qos,size_t stackBytes=size_t(8)<<20):_state(std::make_shared<State>()){
        _state->name=name;_state->qos=qos;
        pthread_attr_t attr;pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr,stackBytes);
        pthread_attr_set_qos_class_np(&attr,qos,0);
        pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
        auto *hold=new std::shared_ptr<State>(_state);
        pthread_t thread;
        if(pthread_create(&thread,&attr,&NWEmulationThread::main,hold)!=0){delete hold;_state->failed=true;}
        pthread_attr_destroy(&attr);
    }
    ~NWEmulationThread(){
        {std::lock_guard<std::mutex> lock(_state->lock);_state->exit=true;}
        _state->wake.notify_all();
    }
    NWEmulationThread(const NWEmulationThread&)=delete;
    NWEmulationThread &operator=(const NWEmulationThread&)=delete;

    bool running() const {return !_state->failed;}
    void async(dispatch_block_t block){
        {std::lock_guard<std::mutex> lock(_state->lock);_state->work.push_back(block);}
        _state->wake.notify_one();
    }
    void setTimer(uint64_t intervalNs,dispatch_block_t handler){
        {std::lock_guard<std::mutex> lock(_state->lock);
            _state->handler=handler;_state->interval=std::chrono::nanoseconds(intervalNs);
            _state->armed=intervalNs>0 && handler;_state->due=Clock::now();}
        _state->wake.notify_one();
    }
    void pauseTimer(bool paused){
        {std::lock_guard<std::mutex> lock(_state->lock);
            _state->armed=!paused && _state->handler && _state->interval.count()>0;_state->due=Clock::now();}
        _state->wake.notify_one();
    }
    void cancelTimer(){
        dispatch_block_t old=nil;
        {std::lock_guard<std::mutex> lock(_state->lock);std::swap(old,_state->handler);_state->armed=false;}
    }
    uint64_t timerFires() const {return _state->fires;}

private:
    using Clock=std::chrono::steady_clock;
    struct State {
        std::mutex lock;
        std::condition_variable wake;
        std::deque<dispatch_block_t> work;
        dispatch_block_t handler=nil;
        Clock::duration interval{};
        Clock::time_point due{};
        bool armed=false,exit=false,failed=false;
        uint64_t fires=0;
        std::string name;
        qos_class_t qos=QOS_CLASS_DEFAULT;
    };
    static void *main(void *context){
        std::shared_ptr<State> state=std::move(*static_cast<std::shared_ptr<State>*>(context));
        delete static_cast<std::shared_ptr<State>*>(context);
        pthread_setname_np(state->name.c_str());
        std::unique_lock<std::mutex> lock(state->lock);
        for(;;){
            if(!state->work.empty()){
                dispatch_block_t block=state->work.front();state->work.pop_front();
                lock.unlock();
                @autoreleasepool{block();block=nil;}
                lock.lock();
                continue;
            }
            if(state->exit)break;
            if(state->armed){
                const auto now=Clock::now();
                if(now>=state->due){
                    const auto late=now-state->due;
                    const uint64_t fires=1+uint64_t(late/state->interval);
                    state->due+=state->interval*int64_t(fires);
                    state->fires=fires;
                    dispatch_block_t handler=state->handler;
                    lock.unlock();
                    @autoreleasepool{handler();handler=nil;}
                    lock.lock();
                    continue;
                }
                state->wake.wait_until(lock,state->due);
            }else{
                state->wake.wait(lock);
            }
        }
        return nullptr;
    }
    std::shared_ptr<State> _state;
};
