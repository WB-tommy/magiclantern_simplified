Crop mode recording
===================

This alters the 1080p and 720p video modes, transforming them
into 3x (1:1) crop modes, by tweaking the sensor registers.

All other behaviors are the same as with Canon's 1080p/720p
implementation: resolution, H.264, RAW, audio, HDMI, preview,
overlays and so on.

EOS M: the 1:1 1920x1280 preset enters x5 zoom about 2 seconds after
closing the menu; OFF goes back to x1. For 1920x1080, set the aspect
ratio in the RAW video menu to 16:9. Focus first, with the preset OFF:
autofocus in x5 may be less accurate.
Values from Danne's crop_rec (magiclantern_hg_02).



:Author: a1ex
:License: GPL
:Summary: Turn the 1080p and 720p video modes into 1:1 sensor crop modes


