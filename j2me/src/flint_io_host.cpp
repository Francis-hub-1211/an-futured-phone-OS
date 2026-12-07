#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <direct.h>
#include <windows.h>

#include "flint_system_api.h"

/* File system for the host: plain relative paths under the emulator's working
 * directory. Flint's paths use '/', which Windows accepts. */

using namespace FlintAPI::IO;

FileResult FlintAPI::IO::finfo(const char *fileName, FileInfo *fileInfo)
{
    if (fileName == NULL) return FILE_RESULT_ERR;
    DWORD attr = GetFileAttributesA(fileName);
    if (attr == INVALID_FILE_ATTRIBUTES) return FILE_RESULT_NO_PATH;
    if (fileInfo != NULL) {
        memset(fileInfo, 0, sizeof(*fileInfo));
        fileInfo->readOnly = (attr & FILE_ATTRIBUTE_READONLY) ? 1 : 0;
        fileInfo->hidden = (attr & FILE_ATTRIBUTE_HIDDEN) ? 1 : 0;
        fileInfo->system = (attr & FILE_ATTRIBUTE_SYSTEM) ? 1 : 0;
        fileInfo->archive = (attr & FILE_ATTRIBUTE_ARCHIVE) ? 1 : 0;
        fileInfo->directory = (attr & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        const char *base = fileName;
        for (const char *p = fileName; *p != 0; p++) {
            if (*p == '/' || *p == '\\') base = p + 1;
        }
        strncpy(fileInfo->name, base, sizeof(fileInfo->name) - 1);
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (GetFileAttributesExA(fileName, GetFileExInfoStandard, &data)) {
            fileInfo->size = data.nFileSizeLow;
            fileInfo->time = ((uint64_t)data.ftLastWriteTime.dwHighDateTime << 32) |
                             data.ftLastWriteTime.dwLowDateTime;
        }
    }
    return FILE_RESULT_OK;
}

FileHandle FlintAPI::IO::fopen(const char *fileName, FileMode mode)
{
    const char *m = "rb";
    switch (mode) {
    case FILE_MODE_READ:          m = "rb"; break;
    case FILE_MODE_WRITE:         m = "r+b"; break;
    case FILE_MODE_APPEND:        m = "ab"; break;
    case FILE_MODE_CREATE_NEW:    m = "wbx"; break;
    case FILE_MODE_CREATE_ALWAYS: m = "wb"; break;
    case FILE_MODE_OPEN_ALWAYS:   m = "a+b"; break;
    default:
        if ((mode & FILE_MODE_APPEND) == FILE_MODE_APPEND) m = "ab";
        else if (mode & FILE_MODE_CREATE_ALWAYS) m = "wb";
        else if (mode & FILE_MODE_READ) m = "rb";
        else m = "r+b";
        break;
    }
    return (FileHandle)::fopen(fileName, m);
}

FileResult FlintAPI::IO::fread(FileHandle handle, void *buff, uint32_t btr, uint32_t *br)
{
    if (handle == NULL) return FILE_RESULT_ERR;
    size_t n = ::fread(buff, 1, btr, (FILE *)handle);
    if (br != NULL) *br = (uint32_t)n;
    return FILE_RESULT_OK;
}

FileResult FlintAPI::IO::fwrite(FileHandle handle, void *buff, uint32_t btw, uint32_t *bw)
{
    if (handle == NULL) return FILE_RESULT_ERR;
    size_t n = ::fwrite(buff, 1, btw, (FILE *)handle);
    if (bw != NULL) *bw = (uint32_t)n;
    return n == btw ? FILE_RESULT_OK : FILE_RESULT_ERR;
}

uint32_t FlintAPI::IO::fsize(FileHandle handle)
{
    if (handle == NULL) return 0;
    long pos = ftell((FILE *)handle);
    fseek((FILE *)handle, 0, SEEK_END);
    long end = ftell((FILE *)handle);
    fseek((FILE *)handle, pos, SEEK_SET);
    return (uint32_t)end;
}

uint32_t FlintAPI::IO::ftell(FileHandle handle)
{
    return handle != NULL ? (uint32_t)::ftell((FILE *)handle) : 0;
}

FileResult FlintAPI::IO::fseek(FileHandle handle, uint32_t offset)
{
    if (handle == NULL) return FILE_RESULT_ERR;
    return ::fseek((FILE *)handle, (long)offset, SEEK_SET) == 0 ? FILE_RESULT_OK : FILE_RESULT_ERR;
}

FileResult FlintAPI::IO::fclose(FileHandle handle)
{
    if (handle == NULL) return FILE_RESULT_ERR;
    return ::fclose((FILE *)handle) == 0 ? FILE_RESULT_OK : FILE_RESULT_ERR;
}

FileResult FlintAPI::IO::fremove(const char *fileName)
{
    return ::remove(fileName) == 0 ? FILE_RESULT_OK : FILE_RESULT_ERR;
}

FileResult FlintAPI::IO::frename(const char *oldName, const char *newName)
{
    ::remove(newName);
    return ::rename(oldName, newName) == 0 ? FILE_RESULT_OK : FILE_RESULT_ERR;
}

DirHandle FlintAPI::IO::opendir(const char *dirName)
{
    size_t n = strlen(dirName);
    char pattern[FILE_NAME_BUFF_SIZE];
    snprintf(pattern, sizeof(pattern), "%s%s*", dirName, (n > 0 && (dirName[n - 1] == '/' || dirName[n - 1] == '\\')) ? "" : "/");
    WIN32_FIND_DATAA *data = (WIN32_FIND_DATAA *)calloc(1, sizeof(WIN32_FIND_DATAA));
    if (data == NULL) return NULL;
    HANDLE h = FindFirstFileA(pattern, data);
    if (h == INVALID_HANDLE_VALUE) {
        free(data);
        return NULL;
    }
    struct DirCtx { HANDLE h; WIN32_FIND_DATAA data; int first; };
    DirCtx *ctx = (DirCtx *)calloc(1, sizeof(DirCtx));
    if (ctx == NULL) {
        FindClose(h);
        free(data);
        return NULL;
    }
    ctx->h = h;
    ctx->data = *data;
    ctx->first = 1;
    free(data);
    return (DirHandle)ctx;
}

FileResult FlintAPI::IO::readdir(DirHandle handle, FileInfo *fileInfo)
{
    struct DirCtx { HANDLE h; WIN32_FIND_DATAA data; int first; };
    DirCtx *ctx = (DirCtx *)handle;
    if (ctx == NULL) return FILE_RESULT_ERR;

    for (;;) {
        if (!ctx->first) {
            if (!FindNextFileA(ctx->h, &ctx->data)) return FILE_RESULT_NO_PATH;
        }
        ctx->first = 0;
        if (strcmp(ctx->data.cFileName, ".") == 0 || strcmp(ctx->data.cFileName, "..") == 0) continue;
        if (fileInfo != NULL) {
            memset(fileInfo, 0, sizeof(*fileInfo));
            fileInfo->directory = (ctx->data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
            fileInfo->readOnly = (ctx->data.dwFileAttributes & FILE_ATTRIBUTE_READONLY) ? 1 : 0;
            fileInfo->size = ctx->data.nFileSizeLow;
            strncpy(fileInfo->name, ctx->data.cFileName, sizeof(fileInfo->name) - 1);
        }
        return FILE_RESULT_OK;
    }
}

FileResult FlintAPI::IO::closedir(DirHandle handle)
{
    struct DirCtx { HANDLE h; WIN32_FIND_DATAA data; int first; };
    DirCtx *ctx = (DirCtx *)handle;
    if (ctx == NULL) return FILE_RESULT_ERR;
    FindClose(ctx->h);
    free(ctx);
    return FILE_RESULT_OK;
}

FileResult FlintAPI::IO::mkdir(const char *path)
{
    if (path == NULL || path[0] == 0) return FILE_RESULT_ERR;
    if (_mkdir(path) == 0) return FILE_RESULT_OK;
    return finfo(path, NULL) == FILE_RESULT_OK ? FILE_RESULT_OK : FILE_RESULT_ERR;
}
