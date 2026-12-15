/* see evdev_replay.h */
#include "evdev_replay.h"

#include <string.h>

int evdev_replay_next(FILE *f, struct input_event *out)
{
    char line[256];

    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || *p == 0) continue;

        unsigned int type, code, value;
        if (sscanf(p, "%x %x %x", &type, &code, &value) != 3) {
            fprintf(stderr, "replay: unparsable trace line: %s", line);
            continue;
        }
        memset(out, 0, sizeof *out);
        out->type = (unsigned short)type;
        out->code = (unsigned short)code;
        out->value = (int)value;
        return 1;
    }

    return 0;
}
