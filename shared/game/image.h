// Button image: reads a PNG and reduces it to its size on screen.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Image {
    int width_ = 0, height_ = 0;
    std::vector<uint8_t> rgba;  // 4 bytes per pixel, straight (not premultiplied) alpha
};

// Reads the file and removes the transparent margins. Call from one of our
// threads, where COM is initialized. false if the file is missing or unreadable.
bool ReadImage(const std::wstring& path_, Image& out);

// Average of the pixels: a large image stays sharp once reduced.
Image Reduce(const Image& source, int width_, int height_);
