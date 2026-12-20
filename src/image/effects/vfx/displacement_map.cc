#include "displacement_map.h"
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstring>

namespace image {

void DisplacementMap::Apply(ImageBuffer& img) const {
    if (!detail::SupportsPackedEffects(img) || !detail::SupportsPackedEffects(map_)) return;
    if (!std::isfinite(scale_)) return;
    int w=img.Width(), h=img.Height();
    int mw=map_.Width(), mh=map_.Height();
    const uint8_t* src  = img.Data();
    const uint8_t* mdat = map_.Data();
    std::vector<uint8_t> out(static_cast<size_t>(w)*h*4, 0);
    for (int y=0;y<h;++y) {
        for (int x=0;x<w;++x) {
            int mx=static_cast<int>(static_cast<int64_t>(x) * mw / w);
            int my=static_cast<int>(static_cast<int64_t>(y) * mh / h);
            int mi=(my*mw+mx)*4;
            float dx=(mdat[mi+0]/127.5f-1.0f)*scale_;
            float dy=(mdat[mi+1]/127.5f-1.0f)*scale_;
            int sx=static_cast<int>(std::clamp(x + double(dx), 0.0, double(w - 1)));
            int sy=static_cast<int>(std::clamp(y + double(dy), 0.0, double(h - 1)));
            std::memcpy(&out[(y*w+x)*4], &src[(sy*w+sx)*4], 4);
        }
    }
    std::memcpy(img.Data(), out.data(), out.size());
}

}  // namespace image
