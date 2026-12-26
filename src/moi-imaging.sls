(library (moi-imaging)
  (export inspect-image decode encode crop rotate
          resize map-pixels grayscale threshold dither)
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
              (gray p output))))))))
