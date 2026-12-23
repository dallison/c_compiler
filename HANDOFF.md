# DaveCC handoff

The OpenJDK / TODO 218 handoff lives in the sibling DaveOS tree:

`~/daveos/AGENT_HANDOFF.md`

This repository holds the in-progress DaveCC, daveld, archivist, and libc
work that port needs. Rebuild with:

```bash
cd ~/c_compiler
arch -arm64 /opt/homebrew/bin/bazel build //:davecc
```

Fix compiler, libc, and linker bugs here. Do not work around them in DaveOS
or OpenJDK. Do not commit unless asked. Do not touch heap locking.
