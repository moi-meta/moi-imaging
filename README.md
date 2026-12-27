# moi-imaging

Decode PNG, JPEG and WebP to moi canvas bitmaps, transform them and export the result. Install with `moi add moi-imaging@0.3.0` on moi 2.9 or later in the 2.x series.

If your installed SDK predates this package version, use the [live registry](https://moi-meta.github.io/moi-registry/?package=moi-imaging).

```sh
moi add moi-imaging@0.3.0 --registry https://moi-meta.github.io/moi-registry/registry-sdk2.json
```

```scheme
(import
  moi/canvas
  moi-imaging:imaging)

(defn thumbnail [bytes]
  (let [image (imaging/decode-to-fit bytes 128 128)]
    (if (canvas/bitmap? image)
      (imaging/encode image :webp 100)
      image)))
```

Use `canvas/render-to-bitmap` to feed artwork directly to these procedures. Each stage is synchronous. Decode and transform large inputs away from drawing callbacks. Use `moi api show moi-imaging/decode` or the [package reference](https://moi-meta.github.io/moi-registry/?package=moi-imaging) for all signatures.

| Procedure | Behavior |
| --- | --- |
| `inspect-image` | Inspect the encoded header and EXIF before allocating pixels. Default budget 2,097,152 pixels. A vector of format, stored width, stored height and orientation (1–8), or #f on rejection. |
| `decode` | Decode a single PNG, JPEG or WebP frame, applying EXIF rotation and mirroring. The input limit is 16 MiB. A canvas bitmap, or #f if invalid, unsupported or over budget. |
| `encode` | Encode the bitmap without metadata. JPEG discards alpha. WebP quality 100 is lossless. A bytevector up to 16 MiB. Raises on invalid arguments or encoding failure. |
| `crop` | Copy an in-bounds rectangular region using integer pixel coordinates. A new canvas bitmap. Raises if the rectangle is outside the source. |
| `rotate` | Rotate in clockwise quarter turns. Negative turns are allowed. A new bitmap, with dimensions exchanged after odd quarter turns. |
| `resize` | Use nearest pixel centers to resize. Suitable for masks and pixel art. A new canvas bitmap. The pixel budget also applies to the destination. |
| `map-pixels` | Apply a procedure in row order to integer #xRRGGBBAA pixels. A new canvas bitmap. The procedure must return unsigned 32-bit integers. |
| `grayscale` | Convert RGB to weighted 8-bit luma. A grayscale bitmap retaining source alpha. |
| `threshold` | Set luma values below the cutoff to black and the rest to white. A two-tone bitmap retaining source alpha. |
| `dither` | Diffuse luminance error across neighboring pixels with Floyd–Steinberg weights. A black and white bitmap retaining source alpha. |

## Photo import in 0.3.0

`(imaging/decode-to-fit bytes max-width max-height [output-pixels [source-pixels]])` accepts a still PNG, JPEG or WebP. The box applies to the displayed image after EXIF rotation or mirroring. The result keeps the aspect ratio to whole pixels and never enlarges the source. Sides range from 1 to 16,384. A 1440 × 2960 screenshot fits a 400 × 1024 box as 400 × 822.

```scheme
(defn preview [bytes]
  (let [result (imaging/decode-to-fit bytes 400 1024 409600 12000000)]
    (case result
      [(invalid) "The image is damaged or incomplete."]
      [(unsupported) "Choose a still PNG, JPEG or WebP."]
      [(over-budget) "Choose a smaller photo."]
      [else result])))
```

The two pixel budgets are independent. The optional fourth argument reduces the result further if necessary (default and maximum 2,097,152). The fifth rejects larger sources before allocating output pixels (default and maximum 16,777,216). The encoded input limit stays at 16 MiB. Incorrect argument types or limits raise an error. File errors return symbols, so use `canvas/bitmap?` or match the result explicitly. All three symbols are truthy.

- `:invalid` covers malformed or truncated streams and unrecognized bytes.
- `:unsupported` covers recognized alternatives such as GIF, TIFF and ISO media containers, animated PNG or WebP and unsupported JPEG modes including CMYK.
- `:over-budget` covers encoded size, source dimensions or pixel count and codec memory limits.

PNG samples pixel centers from each row. JPEG uses a scaled inverse transform before sampling. WebP uses its codec filter. Pixel budgets do not bound total process memory. Multi-scan JPEGs may require up to 64 MiB for coefficient storage and WebP may need full-source workspace. Use small source limits on constrained devices. Keep imports outside the drawing loop. Existing `decode` and `inspect-image` retain their full-size limits and return `#f` on failure.

## Exact regions in 0.3.0

```scheme
(defn tiles [background photo]
  (imaging/copy-regions background
    (list
      (imaging/region photo 0 0 32 32 8 4)
      (imaging/region photo 32 0 32 32 40 4))))
```

For one rectangle use `(imaging/copy-region background source x y width height left top)`. Coordinates are integers in pixels from the top left. The positive width and height give the rectangle starting at (x, y). The destination starts at (left, top). Both rectangles clip together, with no scaling or filtering. Replacement preserves every byte, including RGB beneath zero alpha. Use `composite` for source-over blending.

`region` captures the source bitmap and those six integers. `copy-regions` takes a list of these descriptors. Later entries win overlaps and every read sees the original source, even for self-copies. An empty list or a fully clipped operation still returns a new bitmap. Group adjacent regions from the same source to share one immutable RGBA snapshot. The batch uses one writable destination and makes the final canvas bitmap once.

## Image adjustments in 0.2.0

Each operation returns a new bitmap. Pixels are straight RGBA8 in the input color space. RGB arithmetic operates on the encoded bytes. Results round to the nearest byte (half up) and clamp to 0–255. Fractional controls use 16 fractional bits internally. Invalid arguments raise an error.

```scheme
(import
  moi/canvas
  moi-imaging:imaging)

(defn proof [photo badge]
  (let* [lifted (imaging/brightness photo 12)
         vivid (imaging/contrast lifted 1.15)
         detail (imaging/sharpen vivid 0.6)]
    (imaging/composite detail badge 16 16 0.8)))

(defn cool-preview [photo]
  (imaging/color-matrix (imaging/blur photo 3)
    '#(0.90 0 0 0 0
       0 1 0 0 0
       0 0 1 0 12
       0 0 0 1 0)))
```

| Call | What changes |
| --- | --- |
| `(brightness bitmap delta)` | Add an integer from −255 to 255 to RGB. Zero copies the input. |
| `(contrast bitmap factor)` | Scale RGB around 127.5 by 0–8. Use 1 for neutral contrast or 0 for uniform gray. |
| `(color-matrix bitmap matrix)` | Supply a flat vector of 20 numbers from −1024 to 1024. The four output rows each multiply the original R, G, B and A channels, then add a byte offset. Keep the last row `0 0 0 1 0` to preserve alpha. |
| `(blur bitmap radius)` | Average a square extending 0–16384 pixels in each direction. Only in-bounds pixels count. Alpha weights the colors, so invisible pixels cannot tint a soft edge. A positive radius clears RGB when the averaged alpha rounds to zero. Zero copies every byte. |
| `(sharpen bitmap amount)` | Add the difference from a 3×3 alpha-weighted average, scaled by 0–8. Amount defaults to 1. Preserves coverage and leaves fully transparent pixels intact. |
| `(composite background foreground left top opacity)` | Source-over compositing, cropped to the background. Omit both integer offsets for the origin. Negative offsets clip the top or left edge. Opacity defaults to 1 and scales foreground alpha from 0 to 1. |

Resize before filtering a preview. Cache the result and recompute from the original when a control changes. Repeated edits to a previous result accumulate rounding and clipping.

The [native loops](native/adjustments.h) compile with the plugin on all six targets. Tone and matrix passes use two full RGBA copies including the result. Blur and sharpening use three copies and 16 bytes per column. Sliding window sums keep cost linear in pixel count even at maximum radius. Compositing copies the background twice and reads one foreground copy only when the layers intersect at positive opacity.

## Limits and testing

For full-size decoding the default maximum is 2,097,152 pixels, 16,384 per side, with 16 MiB encoded. Pass a smaller pixel budget to `inspect-image` or `decode` for thumbnails. A valid header does not guarantee a complete stream. Decoding normalizes the eight EXIF orientations. Export strips metadata, including the orientation. JPEG uses RGB and drops alpha. WebP defaults to lossless and JPEG to quality 90. The PNG encoder ignores quality. Animated WebP is unsupported. Color profile conversion is outside the package.

From the SDK checkout, run `moi test --suite package-probe --source ../moi-imaging`. The [engine build](engine/CMakeLists.txt) pins stb, libwebp and the photo readers and includes their notices with each runtime. Desktop runners also build a direct codec round trip. Android targets are ARM64 and x86-64. Desktop targets are Windows x64, Linux x64 and macOS on Intel and Apple silicon. The package requires no camera, filesystem picker or network permission.

The [release probe](tests/probe/main.moi) compares clipped windows to exact Scheme arithmetic and checks allocations on a megapixel input. The [SDK benchmark](https://github.com/moi-meta/moi/blob/main/docs/testing.md#image-adjustments) measures the public operations including copies.

### Native photo benchmarks

Run `cmake -S engine -B out -DCMAKE_BUILD_TYPE=Release`, `cmake --build out --config Release --target bundle` and `ctest --test-dir out -C Release --verbose`. The [measurement tool](engine/measure.c) generates deterministic gradients in a separate process. Each reader then reports the peak resident memory of a fresh native process, including encoded data, destination and codec, across five decodes. Progressive JPEG needs coefficient storage. Lossless WebP can also require source-sized scratch space.

The photo reader uses libpng, zlib, libjpeg-turbo and libwebp. This software is based in part on the work of the Independent JPEG Group. See [the pinned dependencies and notices](engine/photo.cmake).
