#!/bin/bash
# a photo without any transparency in tester's Pictures, to choose as the user picture. FILE photo.jpg goes along
while [ ! -d /home/tester ]; do sleep .2; done
mkdir -p /home/tester/Pictures; cp /out/photo.jpg /home/tester/Pictures/; chown -R 1000:1000 /home/tester/Pictures; ls -ln /home/tester; echo done
