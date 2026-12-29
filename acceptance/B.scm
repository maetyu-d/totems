(run
  (let ((step (at (list 0 1 2 3 4) clock)))
    (when (zmod clock 2)
      (play pulse
        :freq (* 110 (pow 1.5 step))
        :cutoff (+ 400 (* 100 (mod clock 11)))
        :dur 0.16))))
