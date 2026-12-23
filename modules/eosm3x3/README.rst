EOS M 1/3 standby test
======================

EXPERIMENTAL, EOS M firmware 2.0.2 only. Untested on a camera.

In movie standby the EOS M firmware replaces the menu's 1/3 (3x3) sensor
readout with 1/5 (3x5) ("framerate down"), and only restores 1/3 when
H.264 recording starts. This module copies the firmware's "normal" set
(drive mode, frame index, movie size) into the movie mode block while in
standby and posts the firmware's own mode-change event, so Canon's
RecStandby_x1 pipeline should be selected without recording H.264.

Menu: Debug -> EOSM 1/3 standby test. Output goes to the console and to
EOSM3X3.LOG on the card.

All addresses come from static analysis of the 2.0.2 ROM. Nothing is
written to ROM or to camera settings; a reboot undoes everything.

:Author: (experimental)
:License: GPL
:Summary: EOS M: try Canon's own 1/3 readout in movie standby
