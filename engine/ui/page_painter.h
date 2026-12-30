#pragma once

// The thread that draws pages (docs/XR_PORT_AUDIT.md E5). A canvas given this painter keeps its page as a list of what
// was drawn on it (ui_canvas.h PaintList); the painter's thread draws the rectangles the canvas asks for from that list,
// with a FontBank of its own, and leaves them in the canvas's mailbox. The frame thread never rasterises a page: it
// builds the list, compares it with the one before, and uploads what comes back.
//
// The painter has its own thread, apart from the asset loader's: a hovered button's rectangle is a millisecond's work
// and must not wait behind a card face or a texture being decoded.

#include "ui/ui_canvas.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace warlok::ui {

class PagePainter {
public:
    struct Piece { Rect rect; std::vector<uint8_t> pixels; };   // rect.w x rect.h RGBA8
    struct Result {
        uint64_t seq = 0;                 // the canvas's commit this answers (and every one before it)
        std::vector<Piece> pieces;
        float worker_ms = 0.0f;
        std::vector<uint8_t> whole;       // WARLOK_PAINT_VERIFY: the list drawn whole, for the canvas to compare with
    };
    struct Mailbox {
        std::mutex m;
        std::condition_variable cv;
        std::deque<Result> done;          // in the order asked
    };

    PagePainter() = default;
    ~PagePainter();
    PagePainter(const PagePainter&) = delete;
    PagePainter& operator=(const PagePainter&) = delete;

    // share_fonts_with: the frame thread's bank (its font files are shared; the faces are this thread's own).
    // on_thread_start runs first on the new thread (xr::IXrSession::register_worker_thread).
    void start(const FontBank* share_fonts_with, std::function<void()> on_thread_start = {});
    void stop();
    bool running() const { return started_; }
    bool verify() const { return verify_; }

    // Frame thread: `rects` of `list` to draw, for the canvas whose mailbox this is. A job of the same canvas that has not
    // been started takes the newer list and both sets of rectangles: what it would have drawn is under the newer page.
    void submit(const std::shared_ptr<Mailbox>& box, uint64_t seq, std::shared_ptr<const PaintList> list, std::vector<Rect> rects);
    // Blocks until `box` holds the answer to `seq`.
    void wait_for(Mailbox& box, uint64_t seq);
    // Runs `fn` on the painter's thread, in turn (registering it with the XR runtime once the session runs).
    void run_on_thread(std::function<void()> fn);

private:
    struct Job {
        std::shared_ptr<Mailbox> box;
        uint64_t seq = 0;
        std::shared_ptr<const PaintList> list;
        std::vector<Rect> rects;
        std::function<void()> fn;   // run_on_thread
    };
    void thread_main(const FontBank* share_fonts_with, std::function<void()> on_thread_start);

    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> q_;
    std::thread th_;
    bool quit_ = false;
    bool started_ = false;
    bool verify_ = false;
};

} // namespace warlok::ui
