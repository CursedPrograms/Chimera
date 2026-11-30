// Chimera - Filter > Style Transfer: the picture repainted in a painting's style, through ONNX Runtime.
// Four ready styles (PyTorch's fast-neural-style: Candy, Mosaic, Rain Princess, Udnie; BSD-3) or the style of any
// picture you pick (AdaIN, Huang & Belongie 2017; naoto0804/pytorch-AdaIN, MIT). The models (6.5 MB each, AdaIN
// 28 MB) are fetched once, on first use, into F:\AIModels\style when that drive is there, else Chimera's settings.
#pragma once
#include "doc.h"
#include <string>

namespace Style {

enum { CANDY, MOSAIC, RAIN_PRINCESS, UDNIE, FROM_PICTURE, COUNT };
const char* name(int style);

struct Options {
    int style = CANDY;
    int detail = 1024;          // the longest side it works at: smaller gives bigger brush strokes, and it's faster
    float strength = 1.0f;      // 0 the picture as it was, 1 fully styled
    float keepColours = 0.0f;   // 0 the style's colours, 1 the picture's own colours (only the brushwork changes)
    float styleScale = 0.5f;    // FROM_PICTURE: the style picture's size, as a fraction of the working size
};

// out: `in` restyled, same size, alpha kept. stylePic only for FROM_PICTURE. false + err on failure.
bool apply(const Image& in, Image& out, const Options& o, const Image* stylePic, std::string& err);

}  // namespace Style
