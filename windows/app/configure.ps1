. (Join-Path $PSScriptRoot 'portable-common.ps1')
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
$data=Get-HorizonData;$previous=@{}
if(Test-Path -LiteralPath ($data+'\settings.json')){(Read-HorizonJson ($data+'\settings.json')).PSObject.Properties|ForEach-Object {$previous[$_.Name]=$_.Value}}
$form=New-Object Windows.Forms.Form;$form.Text='Horizon Riecoin - Configure';$form.Width=700;$form.Height=655;$form.MinimumSize=New-Object Drawing.Size(600,600);$form.StartPosition='CenterScreen';$form.Font=New-Object Drawing.Font('Segoe UI',10)
$form.BackColor=[Drawing.Color]::FromArgb(8,26,34);$form.ForeColor=[Drawing.Color]::FromArgb(226,248,243)
$panel=New-Object Windows.Forms.TableLayoutPanel;$panel.Dock='Fill';$panel.ColumnCount=2;$panel.Padding=New-Object Windows.Forms.Padding(20);$panel.AutoScroll=$true
[void]$panel.ColumnStyles.Add((New-Object Windows.Forms.ColumnStyle('Percent',37)));[void]$panel.ColumnStyles.Add((New-Object Windows.Forms.ColumnStyle('Percent',63)));$form.Controls.Add($panel)
$controls=@{};$row=0
function Add-Field([string]$key,[string]$title,[string]$fallback='', [bool]$secret=$false){
 $label=New-Object Windows.Forms.Label;$label.Text=$title;$label.AutoSize=$true;$label.Margin=New-Object Windows.Forms.Padding(0,10,10,5)
 $box=New-Object Windows.Forms.TextBox;$box.Dock='Fill';$box.Margin=New-Object Windows.Forms.Padding(0,7,0,7);$box.UseSystemPasswordChar=$secret
 $box.Text=if($previous.ContainsKey($key)){[string]$previous[$key]}else{$fallback};$controls[$key]=$box
 $panel.Controls.Add($label,0,$script:row);$panel.Controls.Add($box,1,$script:row);$script:row++
}
$intro=New-Object Windows.Forms.Label;$intro.Text='Your GPU and accounts. Nothing mines until you click ON. Blank accounts stay disabled.';$intro.AutoSize=$true;$intro.MaximumSize=New-Object Drawing.Size(620,0);$panel.Controls.Add($intro,0,$row);$panel.SetColumnSpan($intro,2);$row++
$label=New-Object Windows.Forms.Label;$label.Text='Preferred CUDA GPU';$label.AutoSize=$true;$label.Margin=New-Object Windows.Forms.Padding(0,12,0,10)
$gpu=New-Object Windows.Forms.ComboBox;$gpu.DropDownStyle='DropDownList';$gpu.Dock='Fill';$devices=@(Get-HorizonDevices)
foreach($dev in $devices){[void]$gpu.Items.Add(($dev.name+' | '+$dev.pci))};if($devices.Count){$gpu.SelectedIndex=0;for($i=0;$i-lt $devices.Count;$i++){if($previous['gpu_uuid']-eq $devices[$i].uuid){$gpu.SelectedIndex=$i}}}else{[void]$gpu.Items.Add('No NVIDIA driver / GPU detected');$gpu.SelectedIndex=0;$gpu.Enabled=$false}
$panel.Controls.Add($label,0,$row);$panel.Controls.Add($gpu,1,$row);$row++
Add-Field 'riecoin_host' 'Riecoin pool host' 'Stelo.xyz'
Add-Field 'riecoin_port' 'Riecoin pool port' '2005'
Add-Field 'riecoin_address' 'Riecoin payout address'
Add-Field 'riecoin_worker' 'Riecoin worker / account'
Add-Field 'riecoin_password' 'Riecoin pool password' '' $true
$buttons=New-Object Windows.Forms.FlowLayoutPanel;$buttons.Dock='Fill';$buttons.FlowDirection='RightToLeft';$buttons.AutoSize=$true
$save=New-Object Windows.Forms.Button;$save.Text='Save';$save.AutoSize=$true;$save.BackColor=[Drawing.Color]::FromArgb(30,100,86)
$cancel=New-Object Windows.Forms.Button;$cancel.Text='Cancel';$cancel.AutoSize=$true;$cancel.DialogResult='Cancel'
$buttons.Controls.Add($save);$buttons.Controls.Add($cancel);$panel.Controls.Add($buttons,0,$row);$panel.SetColumnSpan($buttons,2);$form.CancelButton=$cancel
$save.Add_Click({
 try{
  $v=@{};foreach($key in $controls.Keys){$v[$key]=$controls[$key].Text.Trim();if($v[$key]-match '[\r\n]'){throw 'Values cannot contain line breaks'}}
  foreach($key in @('riecoin_port')){$port=0;if(![int]::TryParse($v[$key],[ref]$port)-or $port-lt 1-or $port-gt 65535){throw 'Enter valid TCP ports (1-65535).'}}
  $v.gpu_uuid=if($devices.Count){$devices[$gpu.SelectedIndex].uuid}else{''}
  Write-HorizonJson ($data+'\settings.json') $v
  Write-HorizonJson ($data+'\riecoin-pool.json') @{schema='riecoin-pool-config-v1';network='mainnet';pool='User configured';host=$v.riecoin_host;port=[int]$v.riecoin_port;payout_address=$v.riecoin_address;payout_label='Horizon-RC2';credential_source=$data+'\riecoin-account.conf';network_mining_enabled=[bool]($v.riecoin_worker-and $v.riecoin_password-and $v.riecoin_address);observability_gate='ready-full-horizon-network-runtime'}
  [IO.File]::WriteAllText(($data+'\riecoin-account.conf'),("mode=pool`nhost="+$v.riecoin_host+"`nport="+$v.riecoin_port+"`npayout_address="+$v.riecoin_address+"`nusername="+$v.riecoin_worker+"`npassword="+$v.riecoin_password+"`n"),[Text.UTF8Encoding]::new($false))
  $form.DialogResult='OK';$form.Close()
 }catch{[void][Windows.Forms.MessageBox]::Show($_.Exception.Message,'Configuration', 'OK','Warning')}
})
$answer=$form.ShowDialog();$form.Dispose();return ($answer-eq 'OK')
