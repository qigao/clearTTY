#ifndef CLEARTTY_TEST_PNG_FIXTURE_H
#define CLEARTTY_TEST_PNG_FIXTURE_H

#define COBJMACROS
#include <windows.h>
#include <wincodec.h>
#include <stdint.h>
#include <stdbool.h>

#define TEST_PNG_LIMIT (32u * 1024u * 1024u)

static HRESULT test_png_path(const char *path, wchar_t wide[2048]) {
    if (path == NULL) return E_INVALIDARG;
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, 2048) > 0 ?
        S_OK : E_INVALIDARG;
}

static bool test_png_size(UINT width, UINT height, UINT channels) {
    return width > 0u && height > 0u && width <= 8192u && height <= 8192u &&
        (channels == 1u || channels == 4u) &&
        (size_t)width * height <= TEST_PNG_LIMIT / channels;
}

static HRESULT test_png_write(IWICImagingFactory *factory, const char *path,
                               UINT width, UINT height, UINT channels, const uint8_t *pixels) {
    wchar_t wide[2048];
    IWICStream *stream = NULL;
    IWICBitmapEncoder *encoder = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    WICPixelFormatGUID required = channels == 1u ? GUID_WICPixelFormat8bppGray : GUID_WICPixelFormat32bppBGRA;
    WICPixelFormatGUID format = required;
    BYTE bgra_row[8192u * 4u];
    HRESULT result;
    if (factory == NULL || pixels == NULL || !test_png_size(width, height, channels)) return E_INVALIDARG;
    result = test_png_path(path, wide);
    if (SUCCEEDED(result)) result = IWICImagingFactory_CreateStream(factory, &stream);
    if (SUCCEEDED(result)) result = IWICStream_InitializeFromFilename(stream, wide, GENERIC_WRITE);
    if (SUCCEEDED(result)) result = IWICImagingFactory_CreateEncoder(factory,
        &GUID_ContainerFormatPng, &GUID_VendorMicrosoft, &encoder);
    if (SUCCEEDED(result)) result = IWICBitmapEncoder_Initialize(encoder,
        (IStream *)stream, WICBitmapEncoderNoCache);
    if (SUCCEEDED(result)) result = IWICBitmapEncoder_CreateNewFrame(encoder, &frame, NULL);
    if (SUCCEEDED(result)) result = IWICBitmapFrameEncode_Initialize(frame, NULL);
    if (SUCCEEDED(result)) result = IWICBitmapFrameEncode_SetSize(frame, width, height);
    if (SUCCEEDED(result)) result = IWICBitmapFrameEncode_SetPixelFormat(frame, &format);
    if (SUCCEEDED(result) && !IsEqualGUID(&format, &required)) result = E_UNEXPECTED;
    if (SUCCEEDED(result) && channels == 1u)
        result = IWICBitmapFrameEncode_WritePixels(frame, height, width, width * height, (BYTE *)pixels);
    if (channels == 4u) {
        UINT row;
        /* The native PNG codec uses BGRA. Reorder bytes only, without a color
         * converter or premultiplication; source pixels remain immutable. */
        for (row = 0u; row < height && SUCCEEDED(result); ++row) {
            UINT x;
            const uint8_t *rgba = pixels + (size_t)row * width * 4u;
            for (x = 0u; x < width; ++x) {
                bgra_row[x * 4u] = rgba[x * 4u + 2u];
                bgra_row[x * 4u + 1u] = rgba[x * 4u + 1u];
                bgra_row[x * 4u + 2u] = rgba[x * 4u];
                bgra_row[x * 4u + 3u] = rgba[x * 4u + 3u];
            }
            result = IWICBitmapFrameEncode_WritePixels(frame, 1u, width * 4u, width * 4u, bgra_row);
        }
    }
    if (SUCCEEDED(result)) result = IWICBitmapFrameEncode_Commit(frame);
    if (SUCCEEDED(result)) result = IWICBitmapEncoder_Commit(encoder);
    if (frame != NULL) IWICBitmapFrameEncode_Release(frame);
    if (encoder != NULL) IWICBitmapEncoder_Release(encoder);
    if (stream != NULL) IWICStream_Release(stream);
    return result;
}

/* Caller owns width*height*channels bytes; never resize/convert to fit an input. */
static HRESULT test_png_read(IWICImagingFactory *factory, const char *path,
                              UINT width, UINT height, UINT channels, uint8_t *pixels) {
    wchar_t wide[2048];
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    WICPixelFormatGUID format;
    WICPixelFormatGUID required = channels == 1u ? GUID_WICPixelFormat8bppGray : GUID_WICPixelFormat32bppBGRA;
    UINT actual_width = 0u, actual_height = 0u;
    HRESULT result;
    if (factory == NULL || pixels == NULL || !test_png_size(width, height, channels)) return E_INVALIDARG;
    result = test_png_path(path, wide);
    if (SUCCEEDED(result)) result = IWICImagingFactory_CreateDecoderFromFilename(factory, wide,
        &GUID_VendorMicrosoft, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder);
    if (SUCCEEDED(result)) result = IWICBitmapDecoder_GetFrame(decoder, 0u, &frame);
    if (SUCCEEDED(result)) result = IWICBitmapFrameDecode_GetSize(frame, &actual_width, &actual_height);
    if (SUCCEEDED(result) && (actual_width != width || actual_height != height)) result = E_UNEXPECTED;
    if (SUCCEEDED(result)) result = IWICBitmapFrameDecode_GetPixelFormat(frame, &format);
    if (SUCCEEDED(result) && !IsEqualGUID(&format, &required)) result = E_UNEXPECTED;
    if (SUCCEEDED(result)) result = IWICBitmapFrameDecode_CopyPixels(frame, NULL,
        width * channels, width * height * channels, pixels);
    if (SUCCEEDED(result) && channels == 4u) {
        size_t i;
        for (i = 0u; i < (size_t)width * height * 4u; i += 4u) {
            uint8_t blue = pixels[i]; pixels[i] = pixels[i + 2u]; pixels[i + 2u] = blue;
        }
    }
    if (frame != NULL) IWICBitmapFrameDecode_Release(frame);
    if (decoder != NULL) IWICBitmapDecoder_Release(decoder);
    return result;
}

#endif
