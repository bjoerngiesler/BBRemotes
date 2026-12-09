#include "CameraFeed.h"

#include <HostNet.h>
#include <Arduino.h>   // millis()

#include <algorithm>
#include <cstring>
#if !defined(_WIN32)
#  include <netdb.h>
#  include <sys/select.h>
#endif

// stb_image, JPEG only: the decoder the camera needs and no more
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "../third_party/stb/stb_image.h"

// The receive timeout ran out (nothing came for a while): not an error
static bool timedOut() {
#if defined(_WIN32)
    int e = WSAGetLastError();
    return e == WSAETIMEDOUT || e == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

static const size_t MAX_BUFFER = 8 * 1024 * 1024;   // no frame is that large: something is wrong, start over

size_t jpegEnd(const uint8_t* b, size_t from, size_t len) {
    size_t p = from + 2;   // after FF D8
    while(true) {
        // a marker: FF (fill bytes FF allowed), then its code
        if(p >= len) return 0;
        if(b[p] != 0xFF) return JPEG_BROKEN;                     // no marker where one must be
        while(p < len && b[p] == 0xFF) p++;
        if(p >= len) return 0;
        uint8_t m = b[p++];
        if(m == 0xD9) return p;                                  // EOI
        if(m == 0x01 || (m >= 0xD0 && m <= 0xD7)) continue;      // no length
        if(p + 2 > len) return 0;
        size_t segLen = (size_t(b[p]) << 8) | b[p + 1];
        if(segLen < 2) return JPEG_BROKEN;
        p += segLen;
        if(m != 0xDA) continue;                                  // not SOS: next segment
        // entropy-coded data after SOS: runs until a marker that isn't a stuffed FF 00 or a restart marker
        while(true) {
            if(p + 1 >= len) return 0;
            if(b[p] == 0xFF && b[p + 1] != 0x00 && !(b[p + 1] >= 0xD0 && b[p + 1] <= 0xD7) && b[p + 1] != 0xFF) break;
            p++;
        }
        // p at FF of the next marker: EOI, or another segment (progressive JPEGs have several scans)
    }
}

static std::string base64(const std::string& in) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    int val = 0, bits = -6;
    for(unsigned char c: in) {
        val = (val << 8) + c; bits += 8;
        while(bits >= 0) { out.push_back(T[(val >> bits) & 0x3F]); bits -= 6; }
    }
    if(bits > -6) out.push_back(T[((val << 8) >> (bits + 8)) & 0x3F]);
    while(out.size() % 4) out.push_back('=');
    return out;
}

void CameraFeed::start(const std::string& url) {
    if(running() && url == url_) return;
    stop();
    url_ = url;
    stop_ = false;
    {
        std::lock_guard<std::mutex> l(mutex_);
        frame_.clear(); w_ = h_ = 0; lastFrameMs_ = 0; fps_ = 0;
        status_ = "Connecting...";
    }
    thread_ = std::thread(&CameraFeed::run, this, url);
}

void CameraFeed::stop() {
    stop_ = true;
    if(thread_.joinable()) thread_.join();
    url_.clear();
}

bool CameraFeed::frameIfNewer(uint64_t& seq, std::vector<uint8_t>& rgba, int& w, int& h) {
    std::lock_guard<std::mutex> l(mutex_);
    if(seq_ == seq || frame_.empty()) return false;
    seq = seq_; rgba = frame_; w = w_; h = h_;
    return true;
}

std::string CameraFeed::status() {
    std::lock_guard<std::mutex> l(mutex_);
    return status_;
}

bool CameraFeed::live() {
    std::lock_guard<std::mutex> l(mutex_);
    return lastFrameMs_ != 0 && millis() - lastFrameMs_ < 2000;
}

void CameraFeed::setStatus(const std::string& s) {
    std::lock_guard<std::mutex> l(mutex_);
    status_ = s;
}

void CameraFeed::publish(const uint8_t* jpeg, size_t len) {
    int w = 0, h = 0, n = 0;
    uint8_t* px = stbi_load_from_memory(jpeg, int(len), &w, &h, &n, 4);
    if(px == nullptr) return;   // a damaged frame: wait for the next
    unsigned long now = millis();
    std::lock_guard<std::mutex> l(mutex_);
    frame_.assign(px, px + size_t(w) * h * 4);
    w_ = w; h_ = h; seq_++;
    lastFrameMs_ = now;
    stbi_image_free(px);
    if(rateStartMs_ == 0) rateStartMs_ = now;
    rateFrames_++;
    if(now - rateStartMs_ >= 1000) { fps_ = rateFrames_ * 1000.0f / (now - rateStartMs_); rateFrames_ = 0; rateStartMs_ = now; }
    char buf[64];
    snprintf(buf, sizeof buf, "%dx%d, %.0f fps", w, h, fps_);
    status_ = buf;
}

// The response body: JPEG after JPEG (the multipart boundaries and part headers between them are skipped by looking
// for the next start of image). Returns false on an error or when stopped; true when the server closed the
// connection (a snapshot URL: fetch again).
bool CameraFeed::readStream(int sock, bool& gotFrame) {
    std::vector<uint8_t> buf;
    bool headerDone = false;
    uint8_t chunk[16384];
    while(!stop_) {
        int n = ::recv(sock, (char*)chunk, sizeof chunk, 0);
        if(n == 0) {   // closed: a snapshot ends so
            if(headerDone && !buf.empty()) {
                for(size_t i = 0; i + 1 < buf.size(); i++)
                    if(buf[i] == 0xFF && buf[i + 1] == 0xD8) { size_t e = jpegEnd(buf.data(), i, buf.size()); if(e && e != JPEG_BROKEN) { publish(buf.data() + i, e - i); gotFrame = true; } break; }
            }
            return headerDone;
        }
        if(n < 0) {
            if(timedOut()) continue;   // the receive timeout: check stop_
            setStatus(std::string("Connection lost: ") + hostnet::lastError());
            return false;
        }
        buf.insert(buf.end(), chunk, chunk + n);
        if(!headerDone) {
            static const char END[] = "\r\n\r\n";
            auto it = std::search(buf.begin(), buf.end(), END, END + 4);
            if(it == buf.end()) { if(buf.size() > 65536) { setStatus("Not an HTTP camera"); return false; } continue; }
            std::string header(buf.begin(), it);
            int code = 0;
            if(sscanf(header.c_str(), "HTTP/%*d.%*d %d", &code) != 1) { setStatus("Not an HTTP camera"); return false; }
            if(code != 200) {
                setStatus("HTTP " + std::to_string(code) + (code == 401 ? " (password? http://user:password@...)" : ""));
                return false;
            }
            buf.erase(buf.begin(), it + 4);
            headerDone = true;
        }
        // every complete JPEG in the buffer; keep the rest
        size_t pos = 0;
        while(true) {
            size_t soi = std::string::npos;
            for(size_t i = pos; i + 1 < buf.size(); i++) if(buf[i] == 0xFF && buf[i + 1] == 0xD8) { soi = i; break; }
            if(soi == std::string::npos) { pos = buf.size() > 0 ? buf.size() - 1 : 0; break; }
            size_t end = jpegEnd(buf.data(), soi, buf.size());
            if(end == 0) { pos = soi; break; }
            if(end == JPEG_BROKEN) { pos = soi + 2; continue; }   // look for the next one
            publish(buf.data() + soi, end - soi);
            gotFrame = true;
            pos = end;
        }
        buf.erase(buf.begin(), buf.begin() + pos);
        if(buf.size() > MAX_BUFFER) buf.clear();
    }
    return false;
}

void CameraFeed::run(std::string url) {
    // http://[user:password@]host[:port][/path]
    std::string rest = url, auth, host, port = "80", path = "/";
    if(rest.compare(0, 7, "http://") == 0) rest = rest.substr(7);
    else if(rest.compare(0, 8, "https://") == 0) { setStatus("https isn't supported: use http://"); return; }
    size_t slash = rest.find('/');
    std::string hostPart = rest.substr(0, slash);
    if(slash != std::string::npos) path = rest.substr(slash);
    size_t at = hostPart.rfind('@');
    if(at != std::string::npos) { auth = hostPart.substr(0, at); hostPart = hostPart.substr(at + 1); }
    size_t colon = hostPart.rfind(':');
    if(colon != std::string::npos && hostPart.find(']') == std::string::npos) { port = hostPart.substr(colon + 1); hostPart = hostPart.substr(0, colon); }
    host = hostPart;
    if(host.empty()) { setStatus("No camera address"); return; }
    if(!hostnet::init()) { setStatus("No network"); return; }

    bool everFrame = false;
    while(!stop_) {
        unsigned long attemptMs = millis();
        bool ok = false, gotFrame = false;
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        if(getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0 || res == nullptr) {
            setStatus("Camera address not found: " + host);
        } else {
            int sock = hostnet::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
            if(sock >= 0) {
                // connect with a timeout (non-blocking, then wait), so an absent camera doesn't hold up stop()
                hostnet::setNonBlocking(sock);
                ::connect(sock, res->ai_addr, (int)res->ai_addrlen);
                // 3 s in steps of 100 ms, so stop() (a new URL) doesn't wait for the whole timeout
                bool connected = false;
                for(int i = 0; i < 30 && !stop_; i++) {
                    fd_set wr; FD_ZERO(&wr); FD_SET(sock, &wr);
                    timeval tv{0, 100000};
                    int r = ::select(sock + 1, nullptr, &wr, nullptr, &tv);
                    if(r == 0) continue;
                    if(r > 0) {
                        int err = 0; socklen_t el = sizeof err;
                        getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&err, &el);
                        connected = err == 0;
                    }
                    break;
                }
                if(stop_) { hostnet::close(sock); freeaddrinfo(res); break; }
                if(!connected) setStatus("Can't reach the camera at " + host + ":" + port);
                else {
                    // blocking again, with a receive timeout so the loop sees stop_
#if defined(_WIN32)
                    u_long off = 0; ioctlsocket(SOCKET(sock), FIONBIO, &off);
                    DWORD to = 500; hostnet::setOption(sock, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
#else
                    int flags = fcntl(sock, F_GETFL, 0); fcntl(sock, F_SETFL, flags & ~O_NONBLOCK);
                    timeval to{0, 500000}; hostnet::setOption(sock, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
#endif
                    std::string req = "GET " + path + " HTTP/1.0\r\nHost: " + host + "\r\nUser-Agent: MonacoDeck\r\nAccept: */*\r\n";
                    if(!auth.empty()) req += "Authorization: Basic " + base64(auth) + "\r\n";
                    req += "\r\n";
                    if(::send(sock, req.c_str(), (int)req.size(), 0) == (int)req.size()) {
                        if(!everFrame) setStatus("Waiting for pictures...");
                        ok = readStream(sock, gotFrame);
                    } else setStatus("Can't send to the camera");
                }
                hostnet::close(sock);
            }
            freeaddrinfo(res);
        }
        everFrame = everFrame || gotFrame;
        if(ok && gotFrame) {
            // a snapshot URL: fetch the next one, at most 20 a second
            while(!stop_ && millis() - attemptMs < 50) delay(5);
            continue;
        }
        if(ok && !gotFrame) setStatus("No pictures from the camera (an MJPEG or JPEG URL?)");
        for(int i = 0; i < 40 && !stop_; i++) delay(50);   // 2 s, then again
    }
}
