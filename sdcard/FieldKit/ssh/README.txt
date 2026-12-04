Field Kit SSH

1. Put your public key (for example the contents of ~/.ssh/id_ed25519.pub) in a
   file named authorized_keys in this folder. One key per line.
2. In Field Kit, open Presets and choose "SSH: off" to start it.
3. Connect from your laptop or phone:  ssh -p 2222 root@<device ip>

Password logins are disabled. The server stops when you leave Field Kit unless
[ssh] keep_running = yes in fieldkit.conf. Every SSH session is logged to
logs/sessions/ unless [logging] sessions = no.
