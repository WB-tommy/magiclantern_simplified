EOS M native 3x3 standby
========================

EXPERIMENTAL, EOS M firmware 2.0.2 only.

Keeps the camera in Canon's 1/3 (3x3) sensor readout during movie standby,
so raw video gets the full 1736x1160 frame with Canon's LiveView and AF.
Stock firmware uses 1/5 (3x5) in standby. The H.264 encoder is not started.

Menu: Movie -> EOSM native 3x3 standby. For 1080p at 30, 25 or 24 fps.
Needs the matching EOS M change in src/raw.c.

AF switches to Canon's 3x5 AF mode and back. While recording raw it stays
in 3x3 and is less accurate: focus before recording.

Limits: no x5 zoom while ON; H.264 recording while ON is untested.
Over HDMI, full-size 3:2 raw showed about 1% broken frames.

Written with an LLM (Claude) from ROM analysis and camera logs.

:Author: (experimental, LLM-assisted)
:License: GPL
:Summary: EOS M: Canon's 3x3 readout in movie standby, for full-height raw video
