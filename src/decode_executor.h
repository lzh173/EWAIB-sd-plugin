// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <condition_variable>
#include <functional>
#include <future>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>
namespace ewaib {
// Candidate jobs borrow one immutable IQ window. Callers drain every future
// before advancing that window; no queue extends across capture windows.
class DecodeExecutor {
    std::mutex mutex_;
    std::condition_variable ready_;
    std::queue<std::function<void()>> jobs_;
    std::vector<std::thread> threads_;
    bool exiting_ = false;
public:
    explicit DecodeExecutor(unsigned count) {
        try {
            for(unsigned i=0;i<count;++i)threads_.emplace_back([this]{
                for(;;){std::function<void()> job;{
                    std::unique_lock<std::mutex> lock(mutex_);
                    ready_.wait(lock,[this]{return exiting_||!jobs_.empty();});
                    if(exiting_&&jobs_.empty())return;
                    job=std::move(jobs_.front());jobs_.pop();
                }job();}
            });
        } catch(...) {shutdown();throw;}
    }
    ~DecodeExecutor(){shutdown();}
    DecodeExecutor(const DecodeExecutor&)=delete;
    DecodeExecutor& operator=(const DecodeExecutor&)=delete;
    void shutdown(){
        {std::lock_guard<std::mutex> lock(mutex_);exiting_=true;}
        ready_.notify_all();for(auto& t:threads_)if(t.joinable())t.join();
    }
    template<class F> auto submit(F f)->std::future<decltype(f())>{
        using Result=decltype(f());
        auto task=std::make_shared<std::packaged_task<Result()>>(std::move(f));
        auto result=task->get_future();{
            std::lock_guard<std::mutex> lock(mutex_);
            jobs_.emplace([task]{(*task)();});
        }ready_.notify_one();return result;
    }
};
}
