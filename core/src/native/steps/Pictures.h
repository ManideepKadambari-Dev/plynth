#pragma once

#include <opencv2/core.hpp>

#include <filesystem>
#include <string>
#include <string_view>

// Reading, resizing and writing the pictures of an export, for the steps that make a picture out of others.
namespace plynth::nativepictures {

// How the numbers of a picture are to be mixed.
enum class PictureKind {
    Colour, // sRGB colours, mixed as light
    Normal, // directions, mixed and then made one long again
    Data,   // plain values
};

// The kind of picture a texture role holds, as nativeTextureKey tells them apart.
PictureKind kindOfRole(std::string_view role);

// A picture with the channels and bits of its file, read from its bytes so any folder name works. Empty when it cannot
// be read.
cv::Mat readPicture(const std::filesystem::path& file);

// Writes a picture as a PNG, which loses nothing, through a file of another name. False when it could not be written.
bool writePicture(const std::filesystem::path& file, const cv::Mat& picture);

// True for a picture of 8 or 16 bits a channel, the ones resized() takes.
bool canResize(const cv::Mat& picture);

// The picture at another size with the same channels and bits. A side made smaller takes the mean of everything a new
// pixel covers, a side made larger is read between its pixels. The fourth channel is always plain values.
cv::Mat resized(const cv::Mat& picture, int width, int height, PictureKind kind);

}
