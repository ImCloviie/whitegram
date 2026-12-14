@echo off
rem Builds WhitegramSetup.exe. Signing is a separate step and is OFF by default.
rem
rem To sign, set in the environment (never in this file or the repo):
rem   WG_SIGN=1
rem   WG_SIGN_THUMBPRINT=<SHA-1 thumbprint of the code-signing cert in the user store>
rem   WG_SIGN_TIMESTAMP=<RFC 3161 URL>   optional, default below
rem The private key stays in the Windows certificate store or on a token.
setlocal
cd /d "%~dp0"

cargo test --release || exit /b 1
cargo build --release || exit /b 1

set "EXE=%~dp0target\release\WhitegramSetup.exe"

if not "%WG_SIGN%"=="1" (
	echo Signing skipped: WG_SIGN is not 1.
	goto done
)
if "%WG_SIGN_THUMBPRINT%"=="" (
	echo WG_SIGN=1 but WG_SIGN_THUMBPRINT is empty.
	exit /b 1
)
if "%WG_SIGN_TIMESTAMP%"=="" set "WG_SIGN_TIMESTAMP=http://timestamp.digicert.com"
signtool sign /sha1 "%WG_SIGN_THUMBPRINT%" /fd SHA256 /tr "%WG_SIGN_TIMESTAMP%" /td SHA256 /d "Whitegram Setup" "%EXE%" || exit /b 1
signtool verify /pa "%EXE%" || exit /b 1

:done
for %%F in ("%EXE%") do echo %%~fF  %%~zF bytes
endlocal
