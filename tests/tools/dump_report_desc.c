// Writes each HID report descriptor to <outdir>/iface<N>.bin for hid-decode.
#include <stdio.h>

#include "usb/hid_report_desc.h"

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <outdir>\n", argv[0]);
        return 2;
    }
    for (size_t i = 0; i < HID_ITF_COUNT; i++) {
        char path[512];
        snprintf(path, sizeof path, "%s/iface%zu.bin", argv[1], i);
        FILE *f = fopen(path, "wb");
        if (f == NULL || fwrite(hid_report_descs[i].data, 1, hid_report_descs[i].len, f) !=
                             hid_report_descs[i].len) {
            perror(path);
            return 1;
        }
        fclose(f);
    }
    return 0;
}
