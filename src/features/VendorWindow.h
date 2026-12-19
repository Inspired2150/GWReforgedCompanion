#pragma once

namespace VendorWindow {
    void Init();
    void Update(bool enabled);
    void Draw();
    void Shutdown();
    bool Owns(uint32_t frame_id);
}
