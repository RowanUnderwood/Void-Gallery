#pragma once

#include <vector>

#include "fx/Debris.h"
#include "modes/CardBatch.h"
#include "modes/Mode.h"

namespace it {

class TunnelMode final : public Mode {
public:
    using Mode::Mode;
    const char* name() const override { return "tunnel"; }
    void enter() override;
    void exit() override;
    void update(float dt, float time) override;
    void render() override;
    size_t texturesNeeded() const override;
    int preferredTextureEdge() const override { return 512; }
    fx::Bounds fxBounds() const override {
        fx::Bounds b = Mode::fxBounds();
        b.wallIsPictures = true;
        return b;
    }
    std::string status() const override { return "tunnel  lights " + ctx_.lights.pathSummary(); }

protected:
    bool fxHit(const fx::Hit& h, bool burn) override;

private:
    struct Task {
        int col;
        float z;
    };
    struct Tile {
        TexRef tex;
        int col;
        float z;
        glm::mat3 uv;
        float burn = -1.0f;  // Light FX: burning away (0..1)
    };
    // Light FX: slots whose picture was knocked out or burnt. They stay empty and travel with the
    // tunnel; once behind the camera the slot is refilled at the far end like any other.
    std::vector<Task> holes_;
    glm::vec3 tileCenter(const Tile& t) const;
    void processSpawns();
    int columnsFor(float radius, float imageSize) const;

    gl::Mesh segment_;  // one shared segment for every tile
    int cols_ = 0, rows_ = 0;
    float rowHeight_ = 0, totalDepth_ = 0, segmentAngle_ = 0, cellWidth_ = 0;
    std::vector<Task> tasks_;
    std::vector<Tile> tiles_;
    CardBatch batch_;
    fx::DebrisField debris_;
};

}  // namespace it
