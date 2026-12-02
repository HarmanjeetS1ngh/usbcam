## What’s new
- ⏱️ Fixed the delay creeping up to about 1 second: the app now reads video on its own thread so frames can no longer pile up, and if it ever falls behind it jumps straight to the newest picture
- 📊 The log now shows how far behind the video got, to make any future delay easy to trace
