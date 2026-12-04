#pragma once
/* Auto-install of the embedded 100% slot. Runs only when /data/garlic/auto100.flag exists. */
int auto100_requested(void);
int auto100_start(int port);   /* spawns a detached bootstrap thread; 0 when started */
