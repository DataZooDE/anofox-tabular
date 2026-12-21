#pragma once
#include <vector>
#include <future>
#include <atomic>
#include <algorithm>
#include <thread>
#include <condition_variable>
#include <deque>
#include <functional>

namespace duckdb {
namespace anofox {
namespace catalogue {
class WorkPool {
	std::mutex mutex;
	std::condition_variable changed;
	std::deque<std::function<void()>> queue;
	std::vector<std::thread> threads;
	bool stopping = false;

	void WorkerLoop() {
		for (;;) {
			std::function<void()> job;
			{
				std::unique_lock<std::mutex> lock(mutex);
				while (!stopping && queue.empty())
					changed.wait(lock);
				if (queue.empty())
					return;
				job = std::move(queue.front());
				queue.pop_front();
			}
			job();
		}
	}

public:
	explicit WorkPool(size_t count) {
		try {
			for (size_t i = 0; i < count; ++i)
				threads.emplace_back(&WorkPool::WorkerLoop, this);
		} catch (...) {
			Stop();
			throw;
		}
	}
	void Stop() {
		{
			std::lock_guard<std::mutex> lock(mutex);
			stopping = true;
		}
		changed.notify_all();
		for (auto &thread : threads)
			thread.join();
		threads.clear();
	}
	~WorkPool() {
		Stop();
	}
	std::future<void> Submit(std::function<void()> function) {
		auto task = std::make_shared<std::packaged_task<void()>>(std::move(function));
		auto future = task->get_future();
		{
			std::lock_guard<std::mutex> lock(mutex);
			queue.emplace_back([task] { (*task)(); });
		}
		changed.notify_one();
		return future;
	}
};
template <class FUNCTION>
auto ParallelMapWorkers(size_t count, size_t workers, FUNCTION function, WorkPool *pool = nullptr)
    -> std::vector<decltype(function(size_t(0), size_t(0)))> {
	std::vector<decltype(function(size_t(0), size_t(0)))> result(count);
	const size_t active = std::min(count, std::max(size_t(1), workers));
	if (active == 0)
		return result;
	if (active == 1) {
		for (size_t i = 0; i < count; ++i)
			result[i] = function(0, i);
		return result;
	}
	std::atomic<size_t> next {0};
	std::atomic<bool> failed {false};
	std::vector<std::future<void>> tasks;
	tasks.reserve(active);
	std::exception_ptr error;
	try {
		for (size_t t = 0; t < active; ++t) {
			auto work = [&, t] {
				try {
					for (size_t i; !failed.load() && (i = next.fetch_add(1)) < count;)
						result[i] = function(t, i);
				} catch (...) {
					failed = true;
					throw;
				}
			};
			tasks.push_back(pool ? pool->Submit(work) : std::async(std::launch::async, work));
		}
	} catch (...) {
		failed = true;
		error = std::current_exception();
	}
	// Join every task even after failure: callbacks may reference the caller's data.
	for (auto &task : tasks)
		try {
			task.get();
		} catch (...) {
			failed = true;
			error = std::current_exception();
		}
	if (error)
		std::rethrow_exception(error);
	return result;
}
template <class FUNCTION>
auto ParallelMap(size_t count, size_t workers, FUNCTION function, WorkPool *pool = nullptr)
    -> std::vector<decltype(function(size_t(0)))> {
	return ParallelMapWorkers(count, workers, [&](size_t, size_t i) { return function(i); }, pool);
}
} // namespace catalogue
} // namespace anofox
} // namespace duckdb
