// // parallel_memcpy_pool.h
// #ifndef PARALLEL_MEMCPY_POOL_H
// #define PARALLEL_MEMCPY_POOL_H
//
// #include <cstring>
// #include <thread>
// #include <vector>
// #include <queue>
// #include <future>
// #include <mutex>
// #include <condition_variable>
// #include <functional>
// #include <memory>
// #include <atomic>
// #include <cstddef>
//
// namespace utils {
//
// // ----------------------------
// // 简易线程池（单例）
// // ----------------------------
// class ThreadPool {
// public:
//     using Task = std::function<void()>;
//
//     static ThreadPool& instance() {
//         static ThreadPool pool;
//         return pool;
//     }
//
//     template<class F, class... Args>
//     auto enqueue(F&& f, Args&&... args)
//         -> std::future<typename std::result_of<F(Args...)>::type> {
//         using return_type = typename std::result_of<F(Args...)>::type;
//
//         auto task = std::make_shared<std::packaged_task<return_type()>>(
//             std::bind(std::forward<F>(f), std::forward<Args>(args)...)
//         );
//
//         std::future<return_type> res = task->get_future();
//         {
//             std::unique_lock<std::mutex> lock(queue_mutex_);
//             if (stop_) {
//                 throw std::runtime_error("enqueue on stopped ThreadPool");
//             }
//             tasks_.emplace([task]() { (*task)(); });
//         }
//         condition_.notify_one();
//         return res;
//     }
//
//     ~ThreadPool() {
//         {
//             std::unique_lock<std::mutex> lock(queue_mutex_);
//             stop_ = true;
//         }
//         condition_.notify_all();
//         for (std::thread &worker : workers_) {
//             if (worker.joinable()) {
//                 worker.join();
//             }
//         }
//     }
//
// private:
//     ThreadPool() {
//         unsigned int threads = std::thread::hardware_concurrency();
//         if (threads == 0) threads = 2;
//         workers_.reserve(threads);
//         for (unsigned int i = 0; i < threads; ++i) {
//             workers_.emplace_back([this] {
//                 while (true) {
//                     Task task;
//                     {
//                         std::unique_lock<std::mutex> lock(this->queue_mutex_);
//                         this->condition_.wait(lock, [this] { return this->stop_ || !this->tasks_.empty(); });
//                         if (this->stop_ && this->tasks_.empty()) {
//                             return;
//                         }
//                         task = std::move(this->tasks_.front());
//                         this->tasks_.pop();
//                     }
//                     task();
//                 }
//             });
//         }
//     }
//
//     std::vector<std::thread> workers_;
//     std::queue<Task> tasks_;
//     std::mutex queue_mutex_;
//     std::condition_variable condition_;
//     bool stop_ = false;
// };
//
// // ----------------------------
// // 多线程 memcpy（使用常驻线程池）
// // ----------------------------
// inline void parallel_memcpy(void* dst, const void* src, std::size_t count) {
//     if (count == 0) return;
//     if (!dst || !src) return;
//
//     constexpr std::size_t CHUNK_SIZE = 512 * 1024; // 128 KB
//
//     if (count <= CHUNK_SIZE) {
//         std::memcpy(dst, src, count);
//         return;
//     }
//
//     const char* src_char = static_cast<const char*>(src);
//     char* dst_char = static_cast<char*>(dst);
//
//     std::size_t num_chunks = (count + CHUNK_SIZE - 1) / CHUNK_SIZE;
//     std::vector<std::future<void>> futures;
//     futures.reserve(num_chunks);
//
//     std::size_t offset = 0;
//     for (std::size_t i = 0; i < num_chunks; ++i) {
//         std::size_t this_size = (offset + CHUNK_SIZE > count) ? (count - offset) : CHUNK_SIZE;
//         char* local_dst = dst_char + offset;
//         const char* local_src = src_char + offset;
//         std::size_t local_count = this_size;
//
//         // 提交到线程池
//         auto fut = ThreadPool::instance().enqueue(
//             [local_dst, local_src, local_count]() {
//                 std::memcpy(local_dst, local_src, local_count);
//             }
//         );
//         futures.emplace_back(std::move(fut));
//         offset += this_size;
//     }
//
//     // 等待所有拷贝完成
//     for (auto& fut : futures) {
//         fut.wait();
//     }
// }
//
// } // namespace utils
//
// #endif // PARALLEL_MEMCPY_POOL_H