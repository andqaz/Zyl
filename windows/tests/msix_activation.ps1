# Активирует приложение из MSIX и подтверждает идентификатор процесса
# для интеграционных тестов WinUI без прямого запуска из WindowsApps.
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class ZylPackage {
 [ComImport,Guid("2E941141-7F97-4756-BA1D-9DECDE894A3D"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
 interface IActivation {
  void ActivateApplication([MarshalAs(UnmanagedType.LPWStr)]string app,
     [MarshalAs(UnmanagedType.LPWStr)]string args,uint options,out uint pid);
 }
 public static int Activate(string app,string args) {
  var type=Type.GetTypeFromCLSID(new Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C"));
  var launcher=(IActivation)Activator.CreateInstance(type);
  launcher.ActivateApplication(app,args,0,out uint pid);
  return (int)pid;
 }
 [DllImport("kernel32",CharSet=CharSet.Unicode,ExactSpelling=true)]
 static extern int GetPackageFullName(IntPtr process,ref uint length,System.Text.StringBuilder value);
 public static string Identity(IntPtr process){
  var name=new System.Text.StringBuilder(256);
  uint length=(uint)name.Capacity;
  int result=GetPackageFullName(process,ref length,name);
  if(result!=0) throw new System.ComponentModel.Win32Exception(result);
  return name.ToString();
 }

}
'@

# Возвращает только новый процесс зарегистрированного у пользователя пакета.
function Start-ZylPackageTest([string]$Arguments) {
 $name=if($env:ZYL_TEST_PACKAGE){$env:ZYL_TEST_PACKAGE}else{'55161andkz.Zyl'}
 if($name -notin '55161andkz.Zyl','Zyl.WinUI.Local'){throw 'Unknown Zyl package'}
 $package=Get-AppxPackage -Name $name
 if(!$package -or $package.Status -ne 'Ok'){throw 'Installed Zyl package unavailable'}
 $existing=@(Get-Process -Name Zyl.Desktop -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Id)
 $started=[ZylPackage]::Activate(($package.PackageFamilyName+'!Zyl'),$Arguments)
 if($started -in $existing){throw 'Existing Zyl window'}
 $process=Get-Process -Id $started
 $identity=[ZylPackage]::Identity($process.Handle)
 if($identity -ne $package.PackageFullName){throw "MSIX identity $identity"}
 Write-Host "MSIX $identity ($($package.SignatureKind))"
 return $process
}
