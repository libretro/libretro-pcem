/*
 * The host's CD-ROM drives for the core's Host CD-ROM Drive option, as the
 * standalone's CD-ROM menu lists them: the letters of CD drives on Windows,
 * the CD media's BSD disks on macOS, the optical drives' device files on
 * Linux. Each entry is the value the core writes into the machine's
 * configuration (a letter, a disk number, a path) and its label.
 */
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOBSD.h>
#include <IOKit/storage/IOCDMedia.h>
#else
#include <unistd.h>
#endif

int lr_list_host_cdroms(char (*list)[2][64], int max) {
        int n = 0;
#ifdef _WIN32
        int c;
        for (c = 'A'; c <= 'Z' && n < max; c++) {
                char s[8];
                snprintf(s, sizeof(s), "%c:\\", c);
                if (GetDriveTypeA(s) != DRIVE_CDROM)
                        continue;
                snprintf(list[n][0], 64, "%c", c);
                snprintf(list[n][1], 64, "%c:", c);
                n++;
        }
#elif defined(__APPLE__)
        io_iterator_t it;
        io_object_t media;
        if (IOServiceGetMatchingServices(kIOMasterPortDefault, IOServiceMatching(kIOCDMediaClass), &it) != KERN_SUCCESS)
                return 0;
        while (n < max && (media = IOIteratorNext(it))) {
                CFTypeRef name = IORegistryEntryCreateCFProperty(media, CFSTR(kIOBSDNameKey), kCFAllocatorDefault, 0);
                char bsd[32];
                int disk;
                if (name && CFGetTypeID(name) == CFStringGetTypeID() &&
                    CFStringGetCString((CFStringRef)name, bsd, sizeof(bsd), kCFStringEncodingUTF8) &&
                    sscanf(bsd, "disk%d", &disk) == 1 && disk > 0 && disk < 128) {
                        snprintf(list[n][0], 64, "%d", disk);
                        snprintf(list[n][1], 64, "/dev/%s", bsd);
                        n++;
                }
                if (name)
                        CFRelease(name);
                IOObjectRelease(media);
        }
        IOObjectRelease(it);
#else
        static const char *devs[] = {"/dev/cdrom", "/dev/sr0", "/dev/sr1", "/dev/sr2", "/dev/sr3"};
        unsigned c;
        for (c = 0; c < sizeof(devs) / sizeof(devs[0]) && n < max; c++) {
                if (access(devs[c], F_OK))
                        continue;
                snprintf(list[n][0], 64, "%s", devs[c]);
                snprintf(list[n][1], 64, "%s", devs[c]);
                n++;
        }
#endif
        return n;
}
