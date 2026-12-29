param([string]$FilePath,[string]$SessionName='phone-session-v3')
$ErrorActionPreference='Stop'
if(!$FilePath){
    Add-Type -AssemblyName System.Windows.Forms
    $dialog=[Windows.Forms.OpenFileDialog]::new()
    $dialog.Title='选择要发送到手机的文件（最大 256 MiB）';$dialog.Multiselect=$false;$dialog.Filter='所有文件 (*.*)|*.*'
    try{if($dialog.ShowDialog() -ne [Windows.Forms.DialogResult]::OK){return};$FilePath=$dialog.FileName}finally{$dialog.Dispose()}
}
& (Join-Path $PSScriptRoot 'manage-lab.ps1') -Action OfferFile -FilePath $FilePath -SessionName $SessionName
