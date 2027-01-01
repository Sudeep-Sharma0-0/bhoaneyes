#!/usr/bin/env bash

python plot_captures.py
rsync -avz ../../captures_out sudip@192.168.219.103:/home/sudip/university/bhoaneyes_assets/
