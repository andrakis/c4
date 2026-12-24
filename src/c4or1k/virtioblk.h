// virtioblk.h -- a disk for the guest (B7): virtio-blk on virtio.c's
// transport, 0x9C000000, line 11. See virtioblk.c.

enum { VIRTIOBLK_INTNO = 11 };

int virtioblk_on();                        // the host gave a disk
void virtioblk_config(int *cfg);           // its 16 config bytes (the capacity, le64)
void virtioblk_request(int queueidx, int head);
