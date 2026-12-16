' Lanzador 100% invisible para Selenium Background Updater
' Ejecuta PowerShell sin parpadeo de consola CMD (SW_HIDE = 0)
Set fso = CreateObject("Scripting.FileSystemObject")
scriptDir = fso.GetParentFolderName(WScript.ScriptFullName)
psScript = fso.BuildPath(scriptDir, "selenium_updater.ps1")
Set objShell = CreateObject("WScript.Shell")
strCommand = "powershell.exe -NoProfile -ExecutionPolicy Bypass -File """ & psScript & """ -Silent"
objShell.Run strCommand, 0, False
