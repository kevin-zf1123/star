#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace windows_batch_fixture {
using Path=std::filesystem::path;
struct File {
    HANDLE handle{INVALID_HANDLE_VALUE};
    File(const Path& path,DWORD access,DWORD share=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,DWORD creation=OPEN_EXISTING):handle(::CreateFileW(path.c_str(),access,share,nullptr,creation,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr)){if(handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Windows test file open failed: "+std::to_string(::GetLastError()));}
    ~File(){if(handle!=INVALID_HANDLE_VALUE)::CloseHandle(handle);}
    File(const File&)=delete;File& operator=(const File&)=delete;
};
struct Identity {std::uint64_t volume{};std::array<unsigned char,16> file{};bool operator==(const Identity&)const=default;};
inline Identity identity(const Path& path){File file(path,FILE_READ_ATTRIBUTES);FILE_ID_INFO info{};if(!::GetFileInformationByHandleEx(file.handle,FileIdInfo,&info,sizeof(info)))throw std::runtime_error("Windows test identity failed");Identity value;value.volume=info.VolumeSerialNumber;std::copy_n(info.FileId.Identifier,16,value.file.begin());return value;}
inline Path directory(){std::array<wchar_t,MAX_PATH> parent{},name{};if(!::GetTempPathW(DWORD(parent.size()),parent.data())||!::GetTempFileNameW(parent.data(),L"bct",0,name.data()))throw std::runtime_error("Windows test temporary name failed");if(!::DeleteFileW(name.data())||!::CreateDirectoryW(name.data(),nullptr))throw std::runtime_error("Windows test temporary directory failed");return std::filesystem::canonical(Path(name.data()));}
inline void hidden(const Path& path){const auto attributes=::GetFileAttributesW(path.c_str());if(attributes==INVALID_FILE_ATTRIBUTES||!::SetFileAttributesW(path.c_str(),attributes|FILE_ATTRIBUTE_HIDDEN))throw std::runtime_error("Windows hidden fixture failed");}
inline bool hidden(const Path& path,bool){const auto value=::GetFileAttributesW(path.c_str());if(value==INVALID_FILE_ATTRIBUTES)throw std::runtime_error("Windows hidden fixture stat failed");return (value&FILE_ATTRIBUTE_HIDDEN)!=0;}
inline void empty(const Path& path){File file(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,CREATE_NEW);}
inline void sparse(const Path& path,std::uint64_t size){File file(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,OPEN_ALWAYS);DWORD done{};if(!::DeviceIoControl(file.handle,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&done,nullptr))throw std::runtime_error("Windows sparse fixture failed");LARGE_INTEGER position;position.QuadPart=LONGLONG(size);if(!::SetFilePointerEx(file.handle,position,nullptr,FILE_BEGIN)||!::SetEndOfFile(file.handle))throw std::runtime_error("Windows sparse fixture size failed");}
inline void mutate_byte(const Path& path,std::uint64_t offset,std::uint8_t value){File file(path,GENERIC_WRITE|FILE_READ_ATTRIBUTES|FILE_WRITE_ATTRIBUTES);FILETIME creation{},access{},modified{};if(!::GetFileTime(file.handle,&creation,&access,&modified))throw std::runtime_error("Windows time capture failed");LARGE_INTEGER at;at.QuadPart=LONGLONG(offset);DWORD written{};if(!::SetFilePointerEx(file.handle,at,nullptr,FILE_BEGIN)||!::WriteFile(file.handle,&value,1,&written,nullptr)||written!=1||!::FlushFileBuffers(file.handle)||!::SetFileTime(file.handle,&creation,&access,&modified))throw std::runtime_error("Windows same-generation byte fixture failed");FILETIME after{};if(!::GetFileTime(file.handle,nullptr,nullptr,&after)||::CompareFileTime(&after,&modified)!=0)throw std::runtime_error("Windows fixture did not restore write time");}
}
