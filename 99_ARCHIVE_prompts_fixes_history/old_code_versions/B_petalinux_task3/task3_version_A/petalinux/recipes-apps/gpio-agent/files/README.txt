Put the existing script here, named exactly "gpio-agent" (no extension), e.g.:
  scp root@<board-ip>:/etc/init.d/gpio-agent  .
The build fails with "file://gpio-agent not found" until you do. That is intended: the script
was not available to the author and must not be guessed.
