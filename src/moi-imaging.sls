(library (moi-imaging)
  (export inspect-image decode encode crop rotate
          resize map-pixels grayscale threshold dither
          brightness contrast color-matrix blur sharpen
          composite)
  (import (chezscheme) (prefix (moi canvas) c:) (prefix (moi layout) l:))

  (define info (foreign-procedure "moi_picture_info" (u8* int int u8*) int))
  (define unpack (foreign-procedure "moi_picture_read" (u8* int u8* int) int))
  (define pack (foreign-procedure "moi_picture_write" (u8* int int int int u8* int) int))

  (define (dimensions width height)
    (unless (and (fixnum? width) (fixnum? height) (<= 1 width 16384) (<= 1 height 16384)
                 (<= (* width height) 2097152))
      (error 'imaging "expected 1..16384 per side and at most 2097152 pixels")))
  (define (size bitmap)
    (unless (c:bitmap? bitmap) (error 'imaging "expected a canvas bitmap"))
    (let* ([box (c:image-size bitmap)] [w (l:width box)] [h (l:height box)])
      (dimensions w h)
      (values w h)))

  (define inspect-image
    (case-lambda
      [(bytes) (inspect-image bytes 2097152)]
      [(bytes budget)
       (unless (and (bytevector? bytes) (fixnum? budget) (<= 1 budget 2097152))
         (error 'inspect-image "expected image bytes and a pixel budget of 1..2097152"))
       (let* ([n (bytevector-length bytes)] [out (make-bytevector 12)]
              [kind (if (<= 8 n 16777216) (info bytes n budget out) 0)])
         (and (positive? kind)
              (vector (vector-ref '#(#f png jpeg webp) kind)
                      (bytevector-s32-native-ref out 0) (bytevector-s32-native-ref out 4)
                      (bytevector-s32-native-ref out 8))))]))

  ;; Map destination coordinates back to a source pixel. The same transform
  ;; serves user-requested rotations and all eight EXIF orientations.
  (define (sample src width height index)
    (dimensions width height)
    (let ([dst (make-bytevector (* 4 width height))])
      (do ([y 0 (+ y 1)]) ((= y height))
        (do ([x 0 (+ x 1)]) ((= x width))
          (bytevector-u32-native-set! dst (* 4 (+ x (* y width)))
            (bytevector-u32-native-ref src (* 4 (index x y))))))
      (c:make-bitmap width height dst)))
  (define (orient pixels w h code)
    (if (= code 1) (c:make-bitmap w h pixels)
        (sample pixels (if (< code 5) w h) (if (< code 5) h w)
          (lambda (x y)
            (let ([a (if (< code 5) x y)] [b (if (< code 5) y x)])
              (+ (if (memv code '(2 3 7 8)) (- w a 1) a)
                 (* w (if (memv code '(3 4 6 7)) (- h b 1) b))))))))
  (define decode
    (case-lambda
      [(bytes) (decode bytes 2097152)]
      [(bytes budget)
       (let ([header (inspect-image bytes budget)])
         (and header
              (let* ([w (vector-ref header 1)] [h (vector-ref header 2)]
                     [pixels (make-bytevector (* w h 4))])
                (and (positive? (unpack bytes (bytevector-length bytes) pixels (bytevector-length pixels)))
                     (orient pixels w h (vector-ref header 3))))))]))
  (define encode
    (case-lambda
      [(bitmap format) (encode bitmap format (if (eq? format 'jpeg) 90 100))]
      [(bitmap format quality)
       (define kind (case format [(png) 1] [(jpeg) 2] [(webp) 3]
                      [else (error 'encode "expected png, jpeg or webp")]))
       (unless (and (fixnum? quality) (<= 1 quality 100)) (error 'encode "expected quality 1..100"))
       (let-values ([(w h) (size bitmap)])
         (let ([src (c:bitmap-rgba bitmap)])
           (let retry ([cap (min 16777216 (+ 4096 (* w h 5)))])
             (let* ([buf (make-bytevector cap)] [n (pack src w h kind quality buf cap)])
               (cond [(positive? n)
                      (let ([result (make-bytevector n)]) (bytevector-copy! buf 0 result 0 n) result)]
                     [(< cap 16777216) (retry 16777216)]
                     [else (error 'encode "image encoder failed or exceeded 16 MiB")])))))]))

  (define (crop bitmap left top width height)
    (dimensions width height)
    (let-values ([(w h) (size bitmap)])
      (unless (and (fixnum? left) (fixnum? top) (<= 0 left (- w width)) (<= 0 top (- h height)))
        (error 'crop "crop outside image"))
      (sample (c:bitmap-rgba bitmap) width height (lambda (x y) (+ x left (* (+ y top) w))))))
  (define (rotate bitmap degrees)
    (unless (and (fixnum? degrees) (zero? (mod degrees 90))) (error 'rotate "expected quarter turns"))
    (let-values ([(w h) (size bitmap)])
      (orient (c:bitmap-rgba bitmap) w h (vector-ref '#(1 6 3 8) (quotient (mod degrees 360) 90)))))
  (define (resize bitmap width height)
    (let-values ([(w h) (size bitmap)])
      (sample (c:bitmap-rgba bitmap) width height
        (lambda (x y)
          (+ (quotient (* (+ 1 (* 2 x)) w) (* 2 width))
             (* w (quotient (* (+ 1 (* 2 y)) h) (* 2 height))))))))

  (define (map-pixels bitmap transform)
    (unless (procedure? transform) (error 'map-pixels "expected a pixel procedure"))
    (let-values ([(w h) (size bitmap)])
      (let ([pixels (c:bitmap-rgba bitmap)])
        (do ([i 0 (+ i 4)]) ((= i (bytevector-length pixels)))
          (bytevector-u32-set! pixels i
            (transform (bytevector-u32-ref pixels i (endianness big))) (endianness big)))
        (c:make-bitmap w h pixels))))
  (define (luma rgba)
    (bitwise-arithmetic-shift-right
      (+ 128 (* 77 (bitwise-bit-field rgba 24 32)) (* 150 (bitwise-bit-field rgba 16 24))
             (* 29 (bitwise-bit-field rgba 8 16))) 8))
  (define (gray rgba value) (+ (* value #x01010100) (bitwise-and rgba 255)))
  (define (grayscale bitmap) (map-pixels bitmap (lambda (p) (gray p (luma p)))))
  (define (threshold bitmap cutoff)
    (unless (and (fixnum? cutoff) (<= 0 cutoff 255)) (error 'threshold "expected cutoff 0..255"))
    (map-pixels bitmap (lambda (p) (gray p (if (< (luma p) cutoff) 0 255)))))
  (define (dither bitmap)
    (let-values ([(w h) (size bitmap)])
      (let ([row (make-vector (+ w 2) 0)] [next (make-vector (+ w 2) 0)] [x 1])
        (define (add! line pos delta) (vector-set! line pos (+ (vector-ref line pos) delta)))
        (map-pixels bitmap
          (lambda (p)
            (let* ([v (+ (luma p) (quotient (vector-ref row x) 16))]
                   [output (if (< v 128) 0 255)]
                   [diff (if (zero? (bitwise-and p 255)) 0 (- v output))])
              (add! row (+ x 1) (* 7 diff))
              (add! next (- x 1) (* 3 diff))
              (add! next x (* 5 diff))
              (add! next (+ x 1) diff)
              (set! x (+ x 1))
              (when (> x w)
                (let ([old row]) (set! row next) (set! next old) (vector-fill! next 0))
                (set! x 1))
              (gray p output)))))))

  ;; The kernels are compiled into the plugin. Only private bytevector
  ;; copies cross the boundary, once per operation. All parameters are
  ;; checked before conversion to bounded native integers.
  (define apply-tone (foreign-procedure "moi_picture_tone" (u8* int int int) void))
  (define apply-matrix (foreign-procedure "moi_picture_matrix" (u8* int u8*) void))
  (define filter-box (foreign-procedure "moi_picture_box" (u8* u8* int int int int u8*) void))
  (define source-over (foreign-procedure "moi_picture_over" (u8* int int u8* int int int int int) void))
  (define unit 65536)
  (define (fixed who value low high)
    (unless (and (real? value) (<= low value high))
      (error who "expected a finite number in range" low high value))
    (exact (round (* value unit))))

  (define (adjust bitmap gain bias)
    (let-values ([(w h) (size bitmap)])
      (let ([pixels (c:bitmap-rgba bitmap)])
        (apply-tone pixels (* w h) gain bias)
        (c:make-bitmap w h pixels))))
  (define (brightness bitmap delta)
    (unless (and (fixnum? delta) (<= -255 delta 255))
      (error 'brightness "expected an integer from -255 to 255"))
    (adjust bitmap unit (* delta unit)))
  (define (contrast bitmap factor)
    (let ([gain (fixed 'contrast factor 0 8)])
      (adjust bitmap gain (div (* 255 (- unit gain)) 2))))

  (define (color-matrix bitmap matrix)
    (unless (and (vector? matrix) (= (vector-length matrix) 20))
      (error 'color-matrix "expected four rows of five coefficients in a flat vector"))
    (let-values ([(w h) (size bitmap)])
      (let ([m (make-bytevector 80)])
        (do ([i 0 (+ i 1)]) ((= i 20))
          (bytevector-s32-native-set! m (* i 4)
            (fixed 'color-matrix (vector-ref matrix i) -1024 1024)))
        (let ([pixels (c:bitmap-rgba bitmap)])
          (apply-matrix pixels (* w h) m)
          (c:make-bitmap w h pixels)))))

  (define (neighborhood bitmap radius strength)
    (let-values ([(w h) (size bitmap)])
      (let ([src (c:bitmap-rgba bitmap)])
        (if (or (= radius 0) (= strength 0))
            (c:make-bitmap w h src)
            (let ([dst (make-bytevector (bytevector-length src))])
              ;; Four unsigned 32-bit column sums per pixel of width.
              (filter-box src dst w h radius strength (make-bytevector (* 16 w) 0))
              (c:make-bitmap w h dst))))))
  (define (blur bitmap radius)
    (unless (and (fixnum? radius) (<= 0 radius 16384))
      (error 'blur "expected an integer radius from 0 to 16384"))
    (neighborhood bitmap radius -1))
  (define sharpen
    (case-lambda
      [(bitmap) (sharpen bitmap 1)]
      [(bitmap amount) (neighborhood bitmap 1 (fixed 'sharpen amount 0 8))]))

  (define composite
    (case-lambda
      [(background foreground) (composite background foreground 0 0 1)]
      [(background foreground left top) (composite background foreground left top 1)]
      [(background foreground left top opacity)
       (unless (and (fixnum? left) (fixnum? top)) (error 'composite "expected integer offsets"))
       (let-values ([(w h) (size background)] [(fw fh) (size foreground)])
         (let ([gain (fixed 'composite opacity 0 1)] [dst (c:bitmap-rgba background)])
           ;; Only intersecting offsets can reach the narrower C ABI.
           (when (and (> gain 0) (< (- fw) left w) (< (- fh) top h))
             (source-over dst w h (c:bitmap-rgba foreground) fw fh left top gain))
           (c:make-bitmap w h dst)))])))
