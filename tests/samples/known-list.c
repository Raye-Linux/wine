/* SPDX-License-Identifier: LGPL-2.1-or-later
 * known-list [32]: the names in \KnownDlls (or \KnownDlls32), sorted, one per
 * line, and whether each section can be mapped. The 32-bit list must be the same
 * whoever fills it and whenever it is asked for. */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <winternl.h>

typedef struct { UNICODE_STRING name, type; } ENTRY;
NTSTATUS NTAPI NtOpenDirectoryObject(HANDLE *, ACCESS_MASK, OBJECT_ATTRIBUTES *);
NTSTATUS NTAPI NtQueryDirectoryObject(HANDLE, void *, ULONG, BOOLEAN, BOOLEAN, ULONG *, ULONG *);
NTSTATUS NTAPI NtOpenSection(HANDLE *, ACCESS_MASK, OBJECT_ATTRIBUTES *);

static int by_name(const void *a, const void *b) { return strcmp(a, b); }

int main(int argc, char **argv)
{
    static char lines[512][160];
    char info[1024];
    ENTRY *entry = (ENTRY *)info;
    UNICODE_STRING str;
    OBJECT_ATTRIBUTES attr;
    HANDLE dir, section;
    ULONG context = 0;
    NTSTATUS status;
    int n = 0;

    RtlInitUnicodeString(&str, argc > 1 && !strcmp(argv[1], "32") ? L"\\KnownDlls32" : L"\\KnownDlls");
    InitializeObjectAttributes(&attr, &str, OBJ_CASE_INSENSITIVE, 0, NULL);
    if ((status = NtOpenDirectoryObject(&dir, 1 /* DIRECTORY_QUERY */, &attr)))
        return printf("no directory: %08lx\n", (unsigned long)status), 1;
    while (n < 512 && NT_SUCCESS(NtQueryDirectoryObject(dir, entry, sizeof(info), TRUE, FALSE, &context, NULL)))
    {
        const char *state = "";
        if (!wcscmp(entry->type.Buffer, L"Section"))
        {
            state = " cannot be mapped";
            InitializeObjectAttributes(&attr, &entry->name, 0, dir, NULL);
            if (!NtOpenSection(&section, SECTION_MAP_READ, &attr))
            {
                void *view = MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0);
                if (view) state = " mapped";
                if (view) UnmapViewOfFile(view);
                CloseHandle(section);
            }
        }
        snprintf(lines[n++], sizeof(lines[0]), "%ls %ls%s", entry->name.Buffer, entry->type.Buffer, state);
    }
    qsort(lines, n, sizeof(lines[0]), by_name);
    for (int i = 0; i < n; i++) puts(lines[i]);
    return 0;
}
