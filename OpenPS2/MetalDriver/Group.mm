// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "group.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <pthread/qos.h>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace nwvk {
namespace {

constexpr size_t MaxText = 1u << 20;

enum { Later, Soon, Now, Ranks };

int Rank() {
    const auto qos = qos_class_self();
    if (qos >= QOS_CLASS_USER_INTERACTIVE) return Now;
    return qos == QOS_CLASS_UNSPECIFIED || qos >= QOS_CLASS_DEFAULT ? Soon : Later;
}

struct Request {
    id<MTLDevice> gpu;
    size_t head;
    const Text& text;
    id<MTLFunction> result = nil;
    std::string error;
    Place place;
    bool done = false;
    int rank = Rank();
};

std::mutex mutex;
std::condition_variable changed;
std::deque<Request*> waiting;
unsigned running = 0;
unsigned limit = 0;
unsigned queued[Ranks]{};

unsigned Turns() {
    static const unsigned cores = std::max(2u, std::thread::hardware_concurrency());
    return limit ? limit : cores;
}

size_t MaxGroup() {
    return limit ? 4 : Place::Size;
}

bool MayRun(int rank) {
    for (int other = rank + 1; other < Ranks; ++other)
        if (queued[other]) return false;
    return running < Turns() + (rank == Now);
}

id<MTLLibrary> Library(id<MTLDevice> gpu, const std::string& source, NSError** error) {
    auto options = [MTLCompileOptions new];
    options.languageVersion = MTLLanguageVersion3_2;
    options.mathMode = MTLMathModeSafe;
    options.preserveInvariance = YES;
    std::string compact;
    if (source.find("\\\n") == source.npos && source.find("\\\r") == source.npos &&
        source.find("R\"") == source.npos) {
        compact.reserve(source.size());
        bool leading = true;
        for (char c : source) {
            if (leading && (c == ' ' || c == '\t')) continue;
            compact.push_back(c);
            leading = c == '\n';
        }
    }
    const auto& input = compact.empty() ? source : compact;
    auto text = [[NSString alloc] initWithBytes:input.data() length:input.size() encoding:NSUTF8StringEncoding];
    if (!text) return nil;
    return CompileLibrary(gpu, text, options, error);
}

size_t Head(std::string_view source) {
    size_t at = 0;
    while (at < source.size() && (source[at] == '#' || source[at] == '\n')) {
        const auto end = source.find('\n', at);
        if (end == source.npos) return 0;
        at = end + 1;
    }
    return source.find("\n#", at) == source.npos ? at : 0;
}

std::vector<Request*> Take(Request* own) {
    std::vector<Request*> group{own};
    waiting.erase(std::ranges::find(waiting, own));
    const std::string_view first = group.front()->text.source;
    const size_t head = own->head;
    size_t bytes = first.size();
    const size_t most = MaxGroup();
    for (auto it = waiting.begin(); head && it != waiting.end() && group.size() < most;) {
        const std::string_view source = (*it)->text.source;
        if ((*it)->gpu == own->gpu && (*it)->rank == own->rank && (*it)->head == head &&
            source.substr(0, head) == first.substr(0, head) && bytes + source.size() <= MaxText) {
            bytes += source.size();
            group.push_back(*it);
            it = waiting.erase(it);
        } else {
            ++it;
        }
    }
    return group;
}

void Compile(id<MTLDevice> gpu, const std::vector<Request*>& group) {
    if (group.size() > 1) {
        std::vector<const Text*> texts;
        for (const auto* r : group) texts.push_back(&r->text);
        if (const auto functions = CompileGroup(gpu, texts); !functions.empty()) {
            const uint32_t name = Place::Name(Join(texts));
            for (size_t i = 0; i < group.size(); ++i) {
                group[i]->result = functions[i];
                group[i]->place.value = name * Place::Size + uint32_t(i);
            }
            return;
        }
    }
    for (auto* r : group) {
        try {
            r->result = CompileAlone(gpu, r->text);
        } catch (const std::exception& e) {
            r->error = e.what();
        }
    }
}

}

id<MTLLibrary> CompileLibrary(id<MTLDevice> gpu, NSString* text, MTLCompileOptions* options, NSError** error) {
    if (SinglePipeline) return [gpu newLibraryWithSource:text options:options error:error];
    __block id<MTLLibrary> library = nil;
    __block NSError* failure = nil;
    auto ready = dispatch_semaphore_create(0);
    [gpu newLibraryWithSource:text options:options completionHandler:^(id<MTLLibrary> result, NSError* err) {
        library = result;
        failure = err;
        dispatch_semaphore_signal(ready);
    }];
    dispatch_semaphore_wait(ready, DISPATCH_TIME_FOREVER);
    if (error) *error = failure;
    return library;
}

uint32_t Place::Name(const std::string& text) {
    uint64_t hash = 14695981039346656037ull;
    for (const unsigned char c : text) hash = (hash ^ c) * 1099511628211ull;
    const auto group = uint32_t(hash ^ hash >> 32) & 0x0fffffff;
    return group ? group : 1;
}

std::string Join(const std::vector<const Text*>& texts) {
    const size_t head = Head(texts.front()->source);
    if (!head) return {};
    const auto start = std::string_view(texts.front()->source).substr(0, head);
    std::string out(start);
    for (size_t i = 0; i < texts.size(); ++i) {
        const std::string_view source = texts[i]->source;
        if (Head(source) != head || source.substr(0, head) != start) return {};
        out.append("namespace p").append(std::to_string(i)).append(" {\n").append(source.substr(head)).append("\n}\n");
    }
    return out;
}

std::vector<id<MTLFunction>> CompileGroup(id<MTLDevice> gpu, const std::vector<const Text*>& texts) {
    const auto source = Join(texts);
    if (source.empty()) return {};
    auto library = Library(gpu, source, nil);
    if (!library) return {};
    std::vector<id<MTLFunction>> out;
    for (size_t i = 0; i < texts.size(); ++i) {
        auto function = [library newFunctionWithName:[NSString stringWithFormat:@"p%zu::%s", i, texts[i]->name.c_str()]];
        if (!function) return {};
        out.push_back(function);
    }
    return out;
}

id<MTLFunction> CompileAlone(id<MTLDevice> gpu, const Text& text) {
    NSError* error = nil;
    auto library = Library(gpu, text.source, &error);
    if (!library) throw std::runtime_error(error.localizedDescription.UTF8String ?: "Metal compilation failed");
    auto function = [library newFunctionWithName:[NSString stringWithUTF8String:text.name.c_str()]];
    if (!function) throw std::runtime_error("Missing translated function");
    return function;
}

id<MTLFunction> CompileWaiting(id<MTLDevice> gpu, const Text& text, Place& place) {
    Request request{gpu, Head(text.source), text, nil, {}, {}, false};
    std::unique_lock lock{mutex};
    waiting.push_back(&request);
    ++queued[request.rank];
    while (!request.done) {
        if (std::ranges::find(waiting, &request) == waiting.end() || !MayRun(request.rank)) {
            changed.wait(lock);
            continue;
        }
        const auto group = Take(&request);
        queued[request.rank] -= unsigned(group.size());
        ++running;
        lock.unlock();
        changed.notify_all();
        @autoreleasepool {
            try {
                Compile(gpu, group);
            } catch (const std::exception& e) {
                for (auto* r : group)
                    if (!r->result) r->error = e.what();
            }
        }
        lock.lock();
        --running;
        for (auto* r : group) r->done = true;
        changed.notify_all();
    }
    lock.unlock();
    if (!request.error.empty()) throw std::runtime_error(request.error);
    place = request.place;
    return request.result;
}

CompilerTurn::CompilerTurn() {
    const int rank = Rank();
    std::unique_lock lock{mutex};
    ++queued[rank];
    changed.wait(lock, [rank] { return MayRun(rank); });
    --queued[rank];
    ++running;
    lock.unlock();
    changed.notify_all();
}

void LimitCompilations(uint32_t count) {
    {
        std::scoped_lock lock{mutex};
        limit = count;
    }
    changed.notify_all();
}

CompilerTurn::~CompilerTurn() {
    {
        std::scoped_lock lock{mutex};
        --running;
    }
    changed.notify_all();
}

}
