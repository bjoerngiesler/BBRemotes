// A camera on the droid, shown on the main screen. Not through Monaco: the camera streams by itself. For now a
// network camera over HTTP -- an MJPEG stream (multipart/x-mixed-replace: ESP32-CAM, IP webcam apps, mjpg-streamer,
// most network cameras) or a single JPEG snapshot, fetched again and again. Other sources (a USB frame grabber for an
// FPV camera) can come in behind the same interface.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class CameraFeed {
public:
    ~CameraFeed() { stop(); }

    //! Start reading `url` (http://[user:password@]host[:port]/path) in a background thread; a running feed for another
    //! URL is stopped first. Reconnects by itself after errors.
    void start(const std::string& url);
    void stop();
    const std::string& url() const { return url_; }
    bool running() const { return thread_.joinable(); }

    //! The newest frame, if it is newer than `seq` (then `seq` is updated): RGBA, w x h
    bool frameIfNewer(uint64_t& seq, std::vector<uint8_t>& rgba, int& w, int& h);
    //! "Connecting...", "HTTP 404", "640x480, 15 fps", ...
    std::string status();
    //! A frame came in the last 2 seconds
    bool live();

private:
    void run(std::string url);
    void setStatus(const std::string& s);
    bool readStream(int sock, bool& gotFrame);
    void publish(const uint8_t* jpeg, size_t len);

    std::string url_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::string status_;
    std::vector<uint8_t> frame_;
    int w_ = 0, h_ = 0;
    uint64_t seq_ = 0;
    unsigned long lastFrameMs_ = 0;
    // frame rate over the last second
    unsigned long rateStartMs_ = 0;
    int rateFrames_ = 0;
    float fps_ = 0;
};

//! Where a complete JPEG ends in buf[from..len), from its start of image (SOI) at buf[from]: the index after its end of
//! image (EOI), 0 if it isn't all there yet, JPEG_BROKEN if it can't be a JPEG. Steps over the segments by their lengths (an EXIF thumbnail inside
//! doesn't end it) and scans the entropy-coded data for the markers. For tests as well.
static const size_t JPEG_BROKEN = ~size_t(0);
size_t jpegEnd(const uint8_t* buf, size_t from, size_t len);
