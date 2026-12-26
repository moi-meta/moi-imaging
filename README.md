# moi-imaging

Decode PNG, JPEG and WebP to moi canvas bitmaps, transform them and export the result. Install with `moi add moi-imaging@0.1.0` on moi 2.9 or later in the 2.x series.

The original moi 2.9.0 installer predates this package. If your SDK snapshot lacks this pin, install it from the [live registry](https://moi-meta.github.io/moi-registry/?package=moi-imaging).

```sh
moi add moi-imaging@0.1.0 --registry https://moi-meta.github.io/moi-registry/registry-sdk2.json
```

```scheme
(import
  moi/canvas
  moi-imaging:imaging)

(defn thumbnail [bytes]
  (let [image (imaging/decode bytes 2000000)]
    (and image
      (imaging/encode (imaging/resize image 128 128) :webp 100))))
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

## Limits and testing

The default maximum is 2,097,152 pixels, 16,384 per side, with 16 MiB encoded. Pass a smaller pixel budget to `inspect-image` or `decode` for thumbnails. A valid header does not guarantee a complete stream. Decoding normalizes the eight EXIF orientations. Export strips metadata, including the orientation. JPEG uses RGB and drops alpha. WebP defaults to lossless and JPEG to quality 90. The PNG encoder ignores quality. Animated WebP is unsupported. Color profile conversion is outside the package.

From the SDK checkout, run `moi test --suite package-probe --source ../moi-imaging`. The [engine build](engine/CMakeLists.txt) pins stb and libwebp and includes their notices with each runtime. Desktop runners also build a direct codec round trip. Android targets are ARM64 and x86-64. Desktop targets are Windows x64, Linux x64 and macOS on Intel and Apple silicon. The package requires no camera, filesystem picker or network permission.
