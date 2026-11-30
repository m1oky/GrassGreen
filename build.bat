@echo off
setlocal
echo [GrassCompiler] Building GrassGreen v4.3.0...
if not exist "bin" mkdir bin
if not exist "obj" mkdir obj

rem Fast build check: Python with parallel compilation
where python >nul 2>&1
if %ERRORLEVEL% equ 0 (
    python tools/fast_build.py
    exit /b %ERRORLEVEL%
)

rem Check if MSVC cl.exe is used
where cl.exe >nul 2>&1
if %ERRORLEVEL% equ 0 (
    echo [GrassCompiler] Compiling with MSVC /MP...
    cl /nologo /std:c++20 /O2 /MP /EHsc /utf-8 /Isrc /Iinclude ^
      src/cli/grassc.cpp src/cli/GrassInstaller.cpp src/cli/GrassPacker.cpp src/cli/GrassDiag.cpp ^
      src/frontend/GrassLexer.cpp src/frontend/GrassSyntax.cpp src/frontend/GrassBytecodeExpr.cpp src/frontend/GrassBytecodeUI.cpp src/frontend/GrassBytecodeStmt.cpp src/frontend/GrassBytecodeControl.cpp src/frontend/GrassBytecodeDecl.cpp src/frontend/GrassParserExpr.cpp src/frontend/GrassParserStmt.cpp src/frontend/GrassParserDecl.cpp ^
      src/frontend/GrassSema.cpp src/frontend/sema/SemaBuiltinsCore.cpp src/frontend/sema/SemaBuiltinsMedia.cpp src/frontend/sema/SemaBuiltinsSys.cpp src/frontend/sema/SemaExpr.cpp src/frontend/sema/SemaStmt.cpp src/frontend/GrassImport.cpp src/frontend/GrassLangGen.cpp ^
      src/native/GrassIR.cpp src/native/GrassIRModule.cpp src/native/GrassIRBuilder.cpp src/native/GrassIRSSA.cpp src/native/GrassIROptPasses.cpp ^
      src/native/GrassNativeCodegen.cpp src/native/GrassASTLowererHelpers.cpp src/native/GrassASTLowererDecl.cpp src/native/GrassASTLowererStmt.cpp src/native/GrassASTLowererExpr.cpp src/native/GrassASTLowererOps.cpp src/native/GrassASTLowererPrimary.cpp ^
      src/native/GrassNativeX86Backend.cpp src/native/GrassNativeX86Insts.cpp src/native/GrassNativeX86Vec.cpp ^
      src/native/GrassNativeOOP.cpp src/native/GrassNativeMemory.cpp src/native/GrassNativeStdlib.cpp src/native/stdlib/NativeStdlibCore.cpp src/native/stdlib/NativeStdlibMedia.cpp src/native/stdlib/NativeStdlibSys.cpp src/native/GrassNativeDebug.cpp ^
      src/native/GrassAdvancedOpt.cpp src/native/GrassAdvancedOptLoops.cpp src/native/GrassAdvancedOptVec.cpp ^
      src/native/GrassX86Encoder.cpp src/native/GrassX86EncoderALU.cpp src/native/GrassX86EncoderFP.cpp src/native/GrassX86EncoderSIMD.cpp ^
      src/native/GrassObjBase.cpp src/native/GrassObjWriter.cpp src/native/GrassObjELF.cpp src/native/GrassObjPE.cpp src/native/GrassObjRuntimeIO.cpp src/native/GrassObjRuntimeSys.cpp src/native/GrassElfWriter.cpp ^
      src/vm/GrassVM.cpp src/vm/builtins/BuiltinCore.cpp src/vm/builtins/BuiltinMedia.cpp src/vm/builtins/BuiltinSys.cpp src/vm/builtins/BuiltinLowLevel.cpp src/vm/GrassOptimizer.cpp src/vm/GrassJIT.cpp src/vm/GrassMemory.cpp src/vm/GrassFFI.cpp ^
      src/baremetal/GrassBoot.cpp src/baremetal/GrassBaremetal.cpp src/baremetal/GrassHAL.cpp src/baremetal/GrassMMIO.cpp src/baremetal/GrassASM.cpp src/baremetal/GrassKeyboard.cpp src/baremetal/GSE.cpp ^
      src/runtime/GrassFsys.cpp src/runtime/GrassNet.cpp src/runtime/GrassWeb.cpp src/runtime/GrassThread.cpp src/runtime/GrassTime.cpp src/runtime/GrassProc.cpp src/runtime/GrassSys.cpp src/runtime/GrassRandom.cpp src/runtime/GrassJson.cpp src/runtime/GrassTg.cpp src/runtime/GrassHardware.cpp ^
      src/media/Grass2DGraphics.cpp src/media/GrassGfx3D.cpp src/media/gui_engine.cpp src/media/GrassAudio.cpp src/media/GrassPhysics.cpp src/media/CoreMath.cpp src/media/FastMath.cpp src/media/GrassMath3D.cpp ^
      /Fe:bin/grassc.exe /link gdiplus.lib gdi32.lib comctl32.lib winmm.lib ws2_32.lib wininet.lib urlmon.lib psapi.lib iphlpapi.lib dxgi.lib pdh.lib
    goto :post_build
)

rem Fallback to sequential g++
echo [GrassCompiler] Compiling with g++...
g++ -std=c++20 -O3 -s -static -static-libgcc -static-libstdc++ -Isrc -Iinclude ^
  src/cli/grassc.cpp src/cli/GrassInstaller.cpp src/cli/GrassPacker.cpp src/cli/GrassDiag.cpp ^
  src/frontend/GrassLexer.cpp src/frontend/GrassSyntax.cpp src/frontend/GrassBytecodeExpr.cpp src/frontend/GrassBytecodeUI.cpp src/frontend/GrassBytecodeStmt.cpp src/frontend/GrassBytecodeControl.cpp src/frontend/GrassBytecodeDecl.cpp src/frontend/GrassParserExpr.cpp src/frontend/GrassParserStmt.cpp src/frontend/GrassParserDecl.cpp ^
  src/frontend/GrassSema.cpp src/frontend/sema/SemaBuiltinsCore.cpp src/frontend/sema/SemaBuiltinsMedia.cpp src/frontend/sema/SemaBuiltinsSys.cpp src/frontend/sema/SemaExpr.cpp src/frontend/sema/SemaStmt.cpp src/frontend/GrassImport.cpp src/frontend/GrassLangGen.cpp ^
  src/native/GrassIR.cpp src/native/GrassIRModule.cpp src/native/GrassIRBuilder.cpp src/native/GrassIRSSA.cpp src/native/GrassIROptPasses.cpp ^
  src/native/GrassNativeCodegen.cpp src/native/GrassASTLowererHelpers.cpp src/native/GrassASTLowererDecl.cpp src/native/GrassASTLowererStmt.cpp src/native/GrassASTLowererExpr.cpp src/native/GrassASTLowererOps.cpp src/native/GrassASTLowererPrimary.cpp ^
  src/native/GrassNativeX86Backend.cpp src/native/GrassNativeX86Insts.cpp src/native/GrassNativeX86Vec.cpp ^
  src/native/GrassNativeOOP.cpp src/native/GrassNativeMemory.cpp src/native/GrassNativeStdlib.cpp src/native/stdlib/NativeStdlibCore.cpp src/native/stdlib/NativeStdlibMedia.cpp src/native/stdlib/NativeStdlibSys.cpp src/native/GrassNativeDebug.cpp ^
  src/native/GrassAdvancedOpt.cpp src/native/GrassAdvancedOptLoops.cpp src/native/GrassAdvancedOptVec.cpp ^
  src/native/GrassX86Encoder.cpp src/native/GrassX86EncoderALU.cpp src/native/GrassX86EncoderFP.cpp src/native/GrassX86EncoderSIMD.cpp ^
  src/native/GrassObjBase.cpp src/native/GrassObjWriter.cpp src/native/GrassObjELF.cpp src/native/GrassObjPE.cpp src/native/GrassObjRuntimeIO.cpp src/native/GrassObjRuntimeSys.cpp src/native/GrassElfWriter.cpp ^
  src/vm/GrassVM.cpp src/vm/builtins/BuiltinCore.cpp src/vm/builtins/BuiltinMedia.cpp src/vm/builtins/BuiltinSys.cpp src/vm/builtins/BuiltinLowLevel.cpp src/vm/GrassOptimizer.cpp src/vm/GrassJIT.cpp src/vm/GrassMemory.cpp src/vm/GrassFFI.cpp ^
  src/baremetal/GrassBoot.cpp src/baremetal/GrassBaremetal.cpp src/baremetal/GrassHAL.cpp src/baremetal/GrassMMIO.cpp src/baremetal/GrassASM.cpp src/baremetal/GrassKeyboard.cpp src/baremetal/GSE.cpp ^
  src/runtime/GrassFsys.cpp src/runtime/GrassNet.cpp src/runtime/GrassWeb.cpp src/runtime/GrassThread.cpp src/runtime/GrassTime.cpp src/runtime/GrassProc.cpp src/runtime/GrassSys.cpp src/runtime/GrassRandom.cpp src/runtime/GrassJson.cpp src/runtime/GrassTg.cpp src/runtime/GrassHardware.cpp ^
  src/media/Grass2DGraphics.cpp src/media/GrassGfx3D.cpp src/media/gui_engine.cpp src/media/GrassAudio.cpp src/media/GrassPhysics.cpp src/media/CoreMath.cpp src/media/FastMath.cpp src/media/GrassMath3D.cpp ^
  -o bin/grassc.exe ^
  -lgdiplus -lgdi32 -lcomctl32 -lwinmm -lws2_32 -lwininet -lurlmon -lpsapi -liphlpapi -ldxgi -lpdh

:post_build
if %ERRORLEVEL% equ 0 (
    copy /Y bin\grassc.exe bin\grg.exe >nul
    echo [GrassCompiler] Build SUCCESSFUL: bin\grassc.exe ^& bin\grg.exe

    echo [GrassCompiler] Building gpm package manager...
    g++ -std=c++17 -O3 -Isrc -Iinclude src/cli/gpm.cpp -o bin/gpm.exe

    echo [GrassCompiler] Building libgrassvm embedded library...
    g++ -std=c++20 -O3 -shared -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic src/vm/grassvm_capi.cpp src/media/Grass2DGraphics.cpp src/media/GrassGfx3D.cpp src/media/GrassPhysics.cpp src/media/GrassMath3D.cpp src/media/GrassAudio.cpp src/media/gui_engine.cpp src/runtime/GrassJson.cpp src/runtime/GrassSys.cpp src/runtime/GrassProc.cpp src/runtime/GrassHardware.cpp src/runtime/GrassTg.cpp src/runtime/GrassNet.cpp src/runtime/GrassTime.cpp src/runtime/GrassFsys.cpp src/runtime/GrassWeb.cpp src/vm/GrassMemory.cpp src/baremetal/GrassHAL.cpp src/baremetal/GrassMMIO.cpp src/baremetal/GrassBaremetal.cpp src/frontend/GrassLangGen.cpp -Isrc -Iinclude -o bin/grassvm.dll "-Wl,--out-implib,bin/grassvm.lib" -lgdiplus -lgdi32 -luser32 -lcomctl32 -lwinmm -lws2_32 -lwininet -lurlmon -lpsapi -liphlpapi -ldxgi -lpdh -ladvapi32
    if %ERRORLEVEL% neq 0 (
        echo [GrassCompiler] Failed to build bin\grassvm.dll
        exit /b %ERRORLEVEL%
    )
    if exist "bin\grassvm.lib" copy /Y bin\grassvm.lib bin\libgrassvm.dll.a >nul

    for /f "delims=" %%G in ('where g++ 2^>nul') do (
        set "MINGW_BIN=%%~dpG"
        goto :copy_mingw_rt
    )
    :copy_mingw_rt
    if defined MINGW_BIN (
        if exist "%MINGW_BIN%libstdc++-6.dll" copy /Y "%MINGW_BIN%libstdc++-6.dll" bin\ >nul
        if exist "%MINGW_BIN%libgcc_s_seh-1.dll" copy /Y "%MINGW_BIN%libgcc_s_seh-1.dll" bin\ >nul
        if exist "%MINGW_BIN%libwinpthread-1.dll" copy /Y "%MINGW_BIN%libwinpthread-1.dll" bin\ >nul
    )

    if exist "C:\GrassGreen" (
        if not exist "C:\GrassGreen\bin" mkdir "C:\GrassGreen\bin"
        if not exist "C:\GrassGreen\lib" mkdir "C:\GrassGreen\lib"
        if not exist "C:\GrassGreen\stdlib" mkdir "C:\GrassGreen\stdlib"
        copy /Y bin\grassc.exe "C:\GrassGreen\bin\grassc.exe" >nul
        copy /Y bin\grg.exe "C:\GrassGreen\bin\grg.exe" >nul
        if exist "bin\gpm.exe" copy /Y bin\gpm.exe "C:\GrassGreen\bin\gpm.exe" >nul
        if exist "bin\*.cmd" copy /Y bin\*.cmd "C:\GrassGreen\bin\" >nul
        if exist "bin\grassvm.dll" copy /Y bin\grassvm.dll "C:\GrassGreen\bin\grassvm.dll" >nul
        if exist "bin\grassvm.lib" copy /Y bin\grassvm.lib "C:\GrassGreen\bin\grassvm.lib" >nul
        if exist "bin\grassvm.lib" copy /Y bin\grassvm.lib "C:\GrassGreen\lib\grassvm.lib" >nul
        if exist "bin\libgrassvm.dll.a" copy /Y bin\libgrassvm.dll.a "C:\GrassGreen\bin\libgrassvm.dll.a" >nul
        if exist "bin\libgrassvm.dll.a" copy /Y bin\libgrassvm.dll.a "C:\GrassGreen\lib\libgrassvm.dll.a" >nul
        if exist "bin\libstdc++-6.dll" copy /Y bin\libstdc++-6.dll "C:\GrassGreen\bin\" >nul
        if exist "bin\libgcc_s_seh-1.dll" copy /Y bin\libgcc_s_seh-1.dll "C:\GrassGreen\bin\" >nul
        if exist "bin\libwinpthread-1.dll" copy /Y bin\libwinpthread-1.dll "C:\GrassGreen\bin\" >nul
        xcopy /Y /E /I stdlib\* "C:\GrassGreen\stdlib\" >nul
        echo [GrassCompiler] Successfully updated global C:\GrassGreen\bin and C:\GrassGreen\lib and synchronized C:\GrassGreen\stdlib
    )
) else (
    echo [GrassCompiler] Build FAILED with code %ERRORLEVEL%
)
exit /b %ERRORLEVEL%
