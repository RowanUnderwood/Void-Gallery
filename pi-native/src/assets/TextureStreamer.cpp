#include "assets/TextureStreamer.h"

#include <SDL.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <limits>

#include "render/MathUtil.h"

namespace it {

namespace {
std::atomic<size_t> gResidentBytes{0};
std::atomic<size_t> gResidentCount{0};
constexpr size_t kMaxInflight = 8;

double nowSeconds() { return SDL_GetTicks64() / 1000.0; }
}  // namespace

GpuTexture::~GpuTexture() {
    if (id) {
        glDeleteTextures(1, &id);
        gResidentBytes -= bytes;
        --gResidentCount;
    }
}

size_t TextureStreamer::residentBytes() { return gResidentBytes; }
size_t TextureStreamer::residentCount() { return gResidentCount; }

TextureStreamer::TextureStreamer(AsyncLoader& loader) : loader_(loader) {}

void TextureStreamer::setSequence(std::shared_ptr<ImageSource> src, std::vector<std::string> keys,
                                  std::vector<std::string> firstKeys) {
    src_ = std::move(src);
    stableKeys_ = !src_ || src_->keysAreStable();
    if (!stableKeys_) cache_.clear();
    recent_.clear();  // frames of the previous source
    master_ = std::move(keys);
    deck_.clear();
    clearBuffer();
    // Served once each before the normal deck (video: frames saved by the last run, for a quick start).
    std::shuffle(firstKeys.begin(), firstKeys.end(), rng());
    first_.assign(firstKeys.begin(), firstKeys.end());
}

void TextureStreamer::replaceKeys(std::vector<std::string> keys) {
    master_ = std::move(keys);
    deck_.clear();  // next draws come from the new list; buffered and on-screen images stay
    failStreak_ = 0;
    retryAt_ = 0.0;
}

void TextureStreamer::configure(size_t maxBuffer, size_t preloadTarget, int maxEdge) {
    if (maxEdge != maxEdge_) {
        maxEdge_ = maxEdge;
        // Buffered textures were decoded at the old size. Images from a file are cheap to decode
        // again; video frames are not (and a slightly different size doesn't matter), so keep those.
        if (stableKeys_) {
            clearBuffer();
            cache_.clear();
            recent_.clear();
        }
    }
    maxBuffer_ = std::max<size_t>(1, maxBuffer);
    preload_ = std::max<size_t>(1, preloadTarget);
    takenSinceReset_ = 0;
    preloaded_ = ready_.size() >= preload_;
}

void TextureStreamer::setAnisotropy(int level) {
    aniso_ = level;
    for (auto& t : ready_) gl::setAnisotropy(t->id, level);
    for (auto& [key, weak] : cache_)
        if (auto t = weak.lock()) gl::setAnisotropy(t->id, level);
}

void TextureStreamer::clearBuffer() {
    ++generation_;  // results of in-flight requests are discarded when they arrive
    inflight_ = 0;
    ready_.clear();
    decoded_.clear();
    takenSinceReset_ = 0;
    preloaded_ = false;
    failStreak_ = 0;
    retryAt_ = 0.0;
}

void TextureStreamer::refillDeck() {
    if (master_.empty()) return;
    // Same as refillDeck() in index.html: repeat the master list if it is smaller than the buffer.
    const size_t target = std::max(master_.size(), maxBuffer_);
    std::vector<std::string> deck;
    deck.reserve(target);
    while (deck.size() < target) deck.insert(deck.end(), master_.begin(), master_.end());
    std::shuffle(deck.begin(), deck.end(), rng());
    deck_.assign(deck.begin(), deck.end());
}

bool TextureStreamer::nextKey(std::string& key) {
    if (!first_.empty()) {
        key = std::move(first_.front());
        first_.pop_front();
        return true;
    }
    if (deck_.empty()) refillDeck();
    if (deck_.empty()) return false;
    key = std::move(deck_.front());
    deck_.pop_front();
    return true;
}

void TextureStreamer::refill() {
    if (!src_ || (master_.empty() && first_.empty())) return;
    if (failStreak_ > 20 && nowSeconds() < retryAt_) return;  // source unavailable: back off
    while (ready_.size() + decoded_.size() + inflight_ < maxBuffer_ && inflight_ < kMaxInflight) {
        std::string key;
        if (!nextKey(key)) return;
        // Stable keys: a texture still on screen is shared instead of decoded again. A video key
        // gives a new random frame every time, so it is always decoded.
        if (auto it = cache_.find(key); stableKeys_ && it != cache_.end()) {
            if (auto shared = it->second.lock()) {  // already resident: reuse, no decode
                ready_.push_back(std::move(shared));
                continue;
            }
            cache_.erase(it);
        }
        ++inflight_;
        const uint64_t gen = generation_;
        loader_.load(src_, key, maxEdge_, [this, gen, key](bool ok, DecodedImage&& img, const std::string& err) {
            if (gen != generation_) return;
            --inflight_;
            if (!ok) {
                lastError_ = err;
                if (++failStreak_ > 20) retryAt_ = nowSeconds() + 2.0;
                std::fprintf(stderr, "[textures] %s\n", err.c_str());
                return;
            }
            failStreak_ = 0;
            decoded_.push_back(Decoded{key, std::move(img)});
        });
    }
}

void TextureStreamer::update(size_t byteBudget, int maxUploads) {
    size_t bytes = 0;
    int uploads = 0;
    while (!decoded_.empty() && uploads < maxUploads) {
        Decoded& d = decoded_.front();
        if (uploads > 0 && bytes + d.img.bytes() > byteBudget) break;
        auto tex = std::make_shared<GpuTexture>();
        tex->id = gl::createTexture(d.img, gl::TextureOptions{true, true, false, aniso_});
        tex->width = d.img.width;
        tex->height = d.img.height;
        tex->hasAlpha = d.img.hasAlpha;
        tex->opaque[0] = d.img.opaqueU0;
        tex->opaque[1] = d.img.opaqueV0;
        tex->opaque[2] = d.img.opaqueU1;
        tex->opaque[3] = d.img.opaqueV1;
        tex->avgColor = {d.img.avgColor[0], d.img.avgColor[1], d.img.avgColor[2]};
        tex->bytes = d.img.bytes() * 4 / 3;  // + mip chain
        tex->key = d.key;
        tex->label = std::move(d.img.label);
        gResidentBytes += tex->bytes;
        ++gResidentCount;
        bytes += d.img.bytes();
        ++uploads;
        if (stableKeys_) cache_[d.key] = tex;
        ready_.push_back(std::move(tex));
        decoded_.pop_front();
    }
    if (!preloaded_ && ready_.size() + takenSinceReset_ >= std::min(preload_, std::max<size_t>(1, master_.size())))
        preloaded_ = true;
    refill();
    if (cache_.size() > 4096) {  // prune dead weak refs occasionally
        for (auto it = cache_.begin(); it != cache_.end();)
            it = it->second.expired() ? cache_.erase(it) : std::next(it);
    }
}

TexRef TextureStreamer::take() {
    if (ready_.empty()) {
        // Video frames: a mode that uses images faster than they can be grabbed (the grid flying
        // fast) gets a frame shown a while ago instead of an empty tile. Least recently shown first.
        // A frame that is no longer on screen (only this pool still holds it), so the same picture is
        // not shown twice at once. If every remembered frame is visible the caller waits, unless the
        // mode needs more pictures than can ever be ready (setAllowVisibleReuse).
        if (stableKeys_ || recent_.empty()) return nullptr;
        const size_t n = recent_.size();
        const size_t start = std::uniform_int_distribution<size_t>(0, n - 1)(rng());
        size_t pick = n;
        for (size_t k = 0; k < n && pick == n; ++k)
            if (recent_[(start + k) % n].use_count() == 1) pick = (start + k) % n;
        if (pick == n) {
            // Only with enough different frames to spread over, and the least-shown of a few random
            // candidates, so repeats are spread thin instead of one frame filling the screen.
            if (!allowVisibleReuse_ || n < std::min<size_t>(maxBuffer_, kRecentFrames)) return nullptr;
            long fewest = std::numeric_limits<long>::max();
            for (int s = 0; s < 8; ++s) {
                const size_t i = std::uniform_int_distribution<size_t>(0, n - 1)(rng());
                if (recent_[i].use_count() < fewest) {
                    fewest = recent_[i].use_count();
                    pick = i;
                }
            }
            ++reusedVisible_;
        }
        TexRef t = recent_[pick];
        recent_.erase(recent_.begin() + static_cast<std::ptrdiff_t>(pick));
        recent_.push_back(t);
        ++reused_;
        return t;
    }
    TexRef t = std::move(ready_.front());
    ready_.pop_front();
    ++takenSinceReset_;
    lastTaken_ = t->label.empty() ? t->key : t->label;
    if (!stableKeys_) {
        recent_.push_back(t);
        while (recent_.size() > std::max(kRecentFrames, maxBuffer_)) recent_.pop_front();
    }
    return t;
}

}  // namespace it
