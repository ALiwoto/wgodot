# wgodot-changes::file
# my own personal script for building wgodot on my own local machine.

param(
	[switch]$Templates,
	[switch]$Game,
	[switch]$Release,
	[switch]$Optimize,
	[switch]$KeepGoing,
	[switch]$DryRun,
	[switch]$LLVM,
	[switch]$Symbols = $true,
	[ValidateRange(0, 2147483647)]
	[int]$Jobs = 0,
	[string]$LLVMDirectory = $env:LLVM_DIR,
	[string]$DiagnosticsDirectory = $env:SCONS_DIAGNOSTICS,
	[string]$LogPath,
	[string]$BuildProfilePath,
	[bool]$ModulesEnabledByDefault = $true,
	[ValidateSet('console', 'gui')]
	[string]$WindowsSubsystem = 'console',
	[string]$PostgreSQLPath,
	[string]$PythonExecutable,
	# Queue an incremental follow-up without overlapping an existing build.
	[ValidateRange(0, 2147483647)]
	[int]$WaitForProcessId = 0,
	[ValidatePattern('^([a-z][a-z0-9_]*)?$')]
	[string]$GameName = '',
	[ValidateSet('client', 'server')]
	[string]$GameTarget = 'client',
	# Optional INI status for background builds; the build process owns completion.
	[string]$StatusPath
)

$ErrorActionPreference = "Stop"
# Python launchers can carry PowerShell 7's module paths into Windows PowerShell.
# Load the module belonging to this host, including its Get-FileHash implementation.
Import-Module "$PSHOME/Modules/Microsoft.PowerShell.Utility/Microsoft.PowerShell.Utility.psd1"

$started = Get-Date -Format o
$buildExitCode = 1
$previousDiagnostics = $env:SCONS_DIAGNOSTICS
$previousPath = $env:PATH
if ($StatusPath) {
	$StatusPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($StatusPath)
	New-Item -ItemType Directory -Path (Split-Path -Parent $StatusPath) -Force | Out-Null
	@(
		'[build]'
		$(if ($WaitForProcessId) { 'state=waiting' } else { 'state=running' })
		"started=$started"
		"pid=$PID"
	) | Set-Content -LiteralPath $StatusPath -Encoding utf8
}

try {
	if ($WaitForProcessId) {
		$previousBuild = Get-Process -Id $WaitForProcessId -ErrorAction SilentlyContinue
		if ($previousBuild) {
			$previousBuild | Wait-Process
		}
		if ($StatusPath) {
			(Get-Content -LiteralPath $StatusPath) -replace '^state=waiting$', 'state=running' |
				Set-Content -LiteralPath $StatusPath -Encoding utf8
		}
	}
	if ($Game -and $Templates) {
		throw "Use either -Game or -Templates."
	}
	if ($Release -and !($Game -or $Templates)) {
		throw "-Release requires -Game or -Templates."
	}
	if ($BuildProfilePath -and !$Game) {
		throw "-BuildProfilePath requires -Game."
	}
	if ($GameName -and !$Game) {
		throw "-GameName requires -Game."
	}
	if ($PSBoundParameters.ContainsKey('GameTarget') -and !$Game) {
		throw "-GameTarget requires -Game."
	}
	if ($BuildProfilePath) {
		$BuildProfilePath = (Resolve-Path -LiteralPath $BuildProfilePath).Path
	}

	$target = "editor"
	$debugSymbols = "yes"
	if ($Templates) {
		$target = if ($Release) { "template_release" } else { "template_debug" }
		$debugSymbols = "no"
	}
	if ($Game) {
		$nativeBuild = & "$PSScriptRoot/get_native_game_build.ps1" -GameName $GameName -GameTarget $GameTarget -Release:$Release
		$target = $nativeBuild.EngineTarget
		if ($Release) {
			$debugSymbols = "no"
		}
	}

	$withPostgreSQL = (!$Game -and !$Templates) -or ($Game -and $nativeBuild.GameTarget -eq 'server')
	if ($withPostgreSQL) {
		if (!$PostgreSQLPath) {
			$PostgreSQLPath = Get-ChildItem -LiteralPath "$env:ProgramFiles/PostgreSQL" -Directory -ErrorAction SilentlyContinue |
				Where-Object { $_.Name -match '^\d+(\.\d+)*$' } |
				Sort-Object { [version]($_.Name + '.0') } -Descending |
				Select-Object -First 1 -ExpandProperty FullName
		}
		if (!$PostgreSQLPath -or !(Test-Path -LiteralPath "$PostgreSQLPath/include/libpq-fe.h" -PathType Leaf)) {
			throw 'Editor/server builds require an installed libpq SDK. Supply -PostgreSQLPath with its installation directory.'
		}
		$PostgreSQLPath = (Resolve-Path -LiteralPath $PostgreSQLPath).Path
	}

	$sconsArgs = @(
		"platform=windows",
		"use_llvm=$($LLVM.IsPresent.ToString().ToLowerInvariant())",
		"arch=x86_64",
		"target=$target",
		"modules_enabled_by_default=$($ModulesEnabledByDefault.ToString().ToLowerInvariant())",
		"debug_symbols=$debugSymbols",
		"link_debug_symbols=$($Symbols.IsPresent.ToString().ToLowerInvariant())",
		"windows_subsystem=$WindowsSubsystem",
		"accesskit=no",
		"angle=no",
		"d3d12=no",
		"winrt=no"
	)
	if ($Jobs -gt 0) {
		$sconsArgs += "-j$Jobs"
	}
	if ($DryRun) {
		$sconsArgs += '--dry-run'
	}
	if ($KeepGoing) {
		$sconsArgs += '--keep-going'
	}
	if ($withPostgreSQL) {
		$sconsArgs += @('module_postgresql_enabled=yes', "postgresql_path=$PostgreSQLPath")
	} else {
		$sconsArgs += 'module_postgresql_enabled=no'
	}

	if (!$Optimize) {
		$sconsArgs += @("optimize=none", "lto=none")
	}

	$binaryPath = Join-Path $PSScriptRoot "bin/godot.windows.$target.x86_64.exe"
	if ($Game) {
		$gameModulePath = $nativeBuild.ModuleDirectory
		$binaryPath = $nativeBuild.TemplatePath
		foreach ($moduleFile in @("SCsub", "config.py", "register_types.h", "main_game.json")) {
			if (!(Test-Path -LiteralPath (Join-Path $gameModulePath $moduleFile) -PathType Leaf)) {
				throw "Generated native game module is missing '$moduleFile': $gameModulePath. The Plan Z C++ exporter must generate this module before -Game can build it."
			}
		}
		$gameManifest = Get-Content -LiteralPath (Join-Path $gameModulePath 'main_game.json') -Raw | ConvertFrom-Json
		if ($gameManifest.format -ne 1 -or !$gameManifest.generation -or !$gameManifest.files) {
			throw "Incomplete or unsupported native game manifest: $gameModulePath/main_game.json. Run the C++ exporter again."
		}
		if ($gameManifest.target -cne $nativeBuild.GameTarget) {
			throw "Native module target '$($gameManifest.target)' does not match requested target '$($nativeBuild.GameTarget)'. Regenerate this module with --target $($nativeBuild.GameTarget): $gameModulePath"
		}

		$sconsArgs += @(
			"wgodot_target=$($nativeBuild.GameTarget)",
			"custom_modules=$gameModulePath",
			"custom_modules_recursive=no",
			"module_main_game_enabled=yes",
			"module_gdscript_enabled=no",
			# Godot applies this to objects and libraries too, preserving both targets.
			"extra_suffix=$($nativeBuild.ExtraSuffix)"
		)
		if ($BuildProfilePath) {
			$sconsArgs += "build_profile=$BuildProfilePath"
		}
	}
	if ($Release) {
		$sconsArgs += "production=yes"
	}

	$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
	if (!$vs) {
		throw "Visual Studio with the C++ x64 build tools was not found."
	}
	# SCons initializes the target's SDK/CRT environment. Running DevShell here
	# repeats that setup before SCons configures the same toolchain again.
	if ($LLVM) {
		if (!$LLVMDirectory) {
			$clangCommand = Get-Command clang-cl -ErrorAction SilentlyContinue
			$candidates = @(
				"$env:ProgramFiles/LLVM"
				if ($clangCommand) { Split-Path (Split-Path $clangCommand.Source -Parent) -Parent }
				"$vs/VC/Tools/Llvm/x64"
			)
			$LLVMDirectory = $candidates | Where-Object {
				Test-Path -LiteralPath "$_/bin/clang-cl.exe" -PathType Leaf
			} | Select-Object -First 1
		}
		if (!$LLVMDirectory) {
			throw 'LLVM was not found in Program Files, on PATH, or in Visual Studio. Install LLVM or supply -LLVMDirectory for a different location.'
		}
		$LLVMDirectory = (Resolve-Path -LiteralPath $LLVMDirectory).Path
		foreach ($tool in @('clang-cl', 'lld-link', 'llvm-lib')) {
			if (!(Test-Path -LiteralPath "$LLVMDirectory/bin/$tool.exe" -PathType Leaf)) {
				throw "LLVM tool is missing: $LLVMDirectory/bin/$tool.exe"
			}
		}
		$env:PATH = "$LLVMDirectory/bin;$env:PATH"
		Write-Host "Using LLVM compiler and linker: $LLVMDirectory"
	} else {
		Write-Host "Using MSVC compiler and linker: $vs"
	}
	if ($withPostgreSQL) {
		$msvcToolsVersion = Get-Content -LiteralPath "$vs/VC/Auxiliary/Build/Microsoft.VCToolsVersion.default.txt"
		$dumpbinPath = "$vs/VC/Tools/MSVC/$msvcToolsVersion/bin/Hostx64/x64/dumpbin.exe"
		if (!(Test-Path -LiteralPath $dumpbinPath -PathType Leaf)) {
			throw "MSVC dependency inspector is missing: $dumpbinPath"
		}
	}

	# Run SCons in the selected interpreter. A pip-generated scons.exe can
	# still point at an uninstalled Python after an interpreter upgrade.
	$pythonArguments = @()
	if (!$PythonExecutable) {
		$pythonLauncher = Get-Command py -ErrorAction SilentlyContinue
		if ($pythonLauncher) {
			$PythonExecutable = $pythonLauncher.Source
			$pythonArguments = @('-3')
		} else {
			$PythonExecutable = (Get-Command python -ErrorAction Stop).Source
		}
	}
	if ($DiagnosticsDirectory) {
		& $PythonExecutable @pythonArguments -c "import importlib.util, sys; sys.exit(importlib.util.find_spec('SCons.Diagnostics') is None)"
		if ($LASTEXITCODE -ne 0) {
			throw 'Build diagnostics require our SCons fork. Select its interpreter with -PythonExecutable.'
		}
		$env:SCONS_DIAGNOSTICS = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($DiagnosticsDirectory)
		if ($LLVM) {
			$sconsArgs += "llvm_diagnostics=$env:SCONS_DIAGNOSTICS/llvm"
		}
		if (!$LogPath) {
			$LogPath = Join-Path $env:SCONS_DIAGNOSTICS "build-$target-$(Get-Date -Format 'yyyyMMdd-HHmmss')-$PID.log"
		}
	}
	if ($LogPath) {
		$LogPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($LogPath)
		$sconsArgs += 'progress=no'
		Write-Host "Timestamped build output: $LogPath"
	}

	# Only the executable being rebuilt needs to close; keep other editors/games open.
	if (!$DryRun) {
		$processName = [IO.Path]::GetFileNameWithoutExtension($binaryPath)
		Get-Process -Name $processName -ErrorAction SilentlyContinue |
			Where-Object { $_.Path -eq $binaryPath } |
			Stop-Process -Force
	}

	Push-Location $PSScriptRoot
	try {
		if ($LogPath) {
			& $PythonExecutable @pythonArguments -u "$PSScriptRoot/misc/utility/wgodot_logged_process.py" `
				--log $LogPath --label "scons-$target" -- $PythonExecutable @pythonArguments -u -m SCons @sconsArgs
		} else {
			& $PythonExecutable @pythonArguments -u -m SCons @sconsArgs
		}
		if ($LASTEXITCODE -ne 0) {
			$buildExitCode = $LASTEXITCODE
			exit $buildExitCode
		}
	}
	finally {
		Pop-Location
	}
	if ($DryRun) {
		Write-Host "Build configuration checked; output would be: $binaryPath"
		$buildExitCode = 0
		return
	}
	$runtimeLibraries = @{}
	if ($withPostgreSQL) {
		# Ship libpq and its installed DLL dependencies; system DLLs stay with Windows.
		$pendingLibraries = @('libpq.dll')
		while ($pendingLibraries.Count) {
			$libraryName = $pendingLibraries[0]
			$pendingLibraries = @($pendingLibraries | Select-Object -Skip 1)
			if ($runtimeLibraries.ContainsKey($libraryName)) {
				continue
			}
			$libraryPath = Join-Path $PostgreSQLPath "bin/$libraryName"
			$dependencies = & $dumpbinPath /NOLOGO /DEPENDENTS $libraryPath
			if ($LASTEXITCODE -ne 0) {
				throw "Cannot inspect PostgreSQL runtime dependencies: $libraryPath"
			}
			foreach ($line in $dependencies) {
				if ($line -match '^\s+([\w.-]+\.dll)\s*$') {
					$dependency = $matches[1]
					if (Test-Path -LiteralPath (Join-Path $PostgreSQLPath "bin/$dependency") -PathType Leaf) {
						$pendingLibraries += $dependency
					}
				}
			}
			$libraryHash = (Get-FileHash -LiteralPath $libraryPath -Algorithm SHA256).Hash.ToLowerInvariant()
			$destination = Join-Path (Split-Path -Parent $binaryPath) $libraryName
			# Identical SDK files can already be loaded by an editor in this directory.
			$needsCopy = !(Test-Path -LiteralPath $destination -PathType Leaf)
			if (!$needsCopy) {
				$needsCopy = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash.ToLowerInvariant() -ne $libraryHash
			}
			if ($needsCopy) {
				Copy-Item -LiteralPath $libraryPath -Destination $destination -Force
			}
			$runtimeLibraries[$libraryName] = $libraryHash
		}
	}
	if ($Game) {
		$buildManifest = @{
			target = $gameManifest.target
			engine_target = $target
			debug_symbols = $debugSymbols -eq 'yes'
			optimize = if ($Optimize) { 'default' } else { 'none' }
			lto = if ($Optimize) { 'default' } else { 'none' }
			generation = $gameManifest.generation
			binary_sha256 = (Get-FileHash -LiteralPath $binaryPath -Algorithm SHA256).Hash.ToLowerInvariant()
			runtime_libraries = $runtimeLibraries
		} | ConvertTo-Json
		[IO.File]::WriteAllText("$binaryPath.native.json", $buildManifest, [Text.UTF8Encoding]::new($false))
	}
	Write-Host "Built: $binaryPath"
	$buildExitCode = 0
}
finally {
	$env:SCONS_DIAGNOSTICS = $previousDiagnostics
	$env:PATH = $previousPath
	if ($StatusPath) {
		$state = if ($buildExitCode -eq 0) { 'succeeded' } else { 'failed' }
		@(
			'[build]'
			"state=$state"
			"exit_code=$buildExitCode"
			"started=$started"
			"finished=$(Get-Date -Format o)"
			"pid=$PID"
			"output=$binaryPath"
		) | Set-Content -LiteralPath $StatusPath -Encoding utf8
	}
}
