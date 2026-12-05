@echo off
rem build-xsd.bat — compile xer_sync_dev.exe with LLVM clang-cl,
rem linking the bootstrap static libs built by bootstrap_windows.sh.
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d C:\Users\alino\repos\xboot

set CLANGCL="C:\Program Files\LLVM\bin\clang-cl.exe"
set XER=C:\Users\alino\repos\XER

set INC=/I"%XER%\tools\xer_sync_dev" /I"%XER%\src" /I"%XER%\src\content\archive" /I"%CD%\jsoncpp\include" /I"%CD%\curl\include" /I"%CD%\libarchive\libarchive" /I"%CD%\zlib" /I"%CD%\b-zlib" /I"C:\Program Files\LLVM\include"

set SRCS=%XER%\tools\xer_sync_dev\main.cc %XER%\tools\xer_sync_dev\commands.cc %XER%\tools\xer_sync_dev\builder.cc %XER%\tools\xer_sync_dev\deps_config.cc %XER%\tools\xer_sync_dev\xer_raw_registry.cc %XER%\tools\xer_sync_dev\selftest.cc %XER%\tools\xer_sync_dev\manifest.cc %XER%\tools\xer_sync_dev\state.cc %XER%\tools\xer_sync_dev\process_util.cc %XER%\tools\xer_sync_dev\git_ops.cc %XER%\tools\xer_sync_dev\analyzer.cc %XER%\tools\xer_sync_dev\cmake_gen.cc %XER%\tools\xer_sync_dev\deps_scan.cc %XER%\src\content\archive\archive_manager.cc

set LIBS=%CD%\b-jsoncpp\lib\jsoncpp.lib %CD%\b-curl\lib\libcurl.lib %CD%\b-libarchive\libarchive\archive.lib %CD%\b-zlib\libzs.lib "C:\Program Files\LLVM\lib\libclang.lib" ws2_32.lib wldap32.lib crypt32.lib advapi32.lib user32.lib bcrypt.lib iphlpapi.lib secur32.lib

%CLANGCL% /std:c++latest /EHsc /O1 /MD /DLIBARCHIVE_STATIC /DCURL_STATICLIB /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DXER_SYNC_DEV_HAVE_LIBCLANG=1 %INC% %SRCS% /Feout\xsd.exe /link %LIBS% > xsd-build.log 2>&1
echo rc=%ERRORLEVEL%
if exist out\xsd.exe echo XSD-BUILT
