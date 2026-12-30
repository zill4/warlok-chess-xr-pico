#include "ui/page_painter.h"
#include "core/log.h"

#include <chrono>
#include <cstdlib>

namespace warlok::ui {

PagePainter::~PagePainter() {
    stop();
}

void PagePainter::start(const FontBank* share_fonts_with, std::function<void()> on_thread_start) {
    if (started_) return;
    verify_ = std::getenv("WARLOK_PAINT_VERIFY") != nullptr;
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = false;
    }
    th_ = std::thread([this, share_fonts_with, fn = std::move(on_thread_start)] { thread_main(share_fonts_with, fn); });
    started_ = true;
}

void PagePainter::stop() {
    if (!started_) return;
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
    }
    cv_.notify_all();
    if (th_.joinable()) th_.join();
    started_ = false;
    std::lock_guard<std::mutex> lock(m_);
    q_.clear();
}

void PagePainter::submit(const std::shared_ptr<Mailbox>& box, uint64_t seq, std::shared_ptr<const PaintList> list, std::vector<Rect> rects) {
    {
        std::lock_guard<std::mutex> lock(m_);
        for (auto& j : q_) {
            if (j.box != box) continue;
            j.seq = seq;
            j.list = std::move(list);
            j.rects.insert(j.rects.end(), rects.begin(), rects.end());
            merge_paint_rects(j.rects);
            return;
        }
        Job j;
        j.box = box;
        j.seq = seq;
        j.list = std::move(list);
        j.rects = std::move(rects);
        q_.push_back(std::move(j));
    }
    cv_.notify_one();
}

void PagePainter::run_on_thread(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lock(m_);
        Job j;
        j.fn = std::move(fn);
        q_.push_back(std::move(j));
    }
    cv_.notify_one();
}

void PagePainter::wait_for(Mailbox& box, uint64_t seq) {
    std::unique_lock<std::mutex> lock(box.m);
    box.cv.wait(lock, [&] { return !box.done.empty() && box.done.back().seq >= seq; });
}

void PagePainter::thread_main(const FontBank* share_fonts_with, std::function<void()> on_thread_start) {
    if (on_thread_start) on_thread_start();
    // This thread's own fonts: FreeType faces and glyph caches are not safe to share with the frame thread.
    FontBank bank;
    bank.init(share_fonts_with);
    // With nothing to draw, the sizes pages measure their words at are worked out ahead of them, one font at one size at
    // a time (FontBank::warm_advances: a millisecond or two each): a page built for the first time then finds its
    // measurements in the shared table, where it paid FreeType for each on the frame thread.
    constexpr int kWarmFrom = 8, kWarmTo = 120, kRoles = 9;   // a long name is fitted from 96 px down, a size at a time
    int warm = 0;
    std::unique_lock<std::mutex> lock(m_);
    for (;;) {
        if (!quit_ && q_.empty() && warm < (kWarmTo - kWarmFrom + 1) * kRoles) {
            lock.unlock();
            bank.warm_advances(static_cast<FontRole>(warm % kRoles), kWarmFrom + warm / kRoles);
            ++warm;
            lock.lock();
            continue;
        }
        cv_.wait(lock, [this] { return quit_ || !q_.empty(); });
        if (quit_) break;
        Job job = std::move(q_.front());
        q_.pop_front();
        lock.unlock();

        if (job.fn) {
            job.fn();
        } else if (job.box && job.list) {
            const auto t0 = std::chrono::steady_clock::now();
            Result res;
            res.seq = job.seq;
            res.pieces.reserve(job.rects.size());
            for (const Rect& r : job.rects) {
                Piece p;
                p.rect = r;
                UiCanvas::replay(*job.list, r, bank, p.pixels);
                res.pieces.push_back(std::move(p));
            }
            res.worker_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (verify_) {
                UiCanvas::replay(*job.list, { 0, 0, static_cast<int>(job.list->w), static_cast<int>(job.list->h) }, bank, res.whole);
            }
            {
                std::lock_guard<std::mutex> box_lock(job.box->m);
                job.box->done.push_back(std::move(res));
            }
            job.box->cv.notify_all();
        }
        job = Job{};   // the list goes before the lock is taken again
        lock.lock();
    }
    lock.unlock();
    bank.shutdown();
}

} // namespace warlok::ui
