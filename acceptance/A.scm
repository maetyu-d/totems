(run
  (when (zmod clock 4)
    (play pulse :freq 220 :amp 0.08 :dur 0.11))
  (when (zmod clock 3)))
