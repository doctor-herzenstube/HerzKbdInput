# HerzKbdInput

Kernel-mode driver and console application for keyboard input simulation.

## Description

The driver simulates key presses at the Windows kernel level by calling the internal callback of the KbdClass driver
The driver searches for the callback function in the kbdclass driver by analyzing the i8042prt device structures and calls the callback through DPC

Inspired by https://github.com/nbqofficial/norsefire