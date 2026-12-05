# Writes src\FileSize\Strings\<language>\Resources.resw from tools\strings.json,
# the one table every translation lives in, so each language has the same
# keys. Run it after changing strings.json:
#
#   .\tools\Generate-Strings.ps1
#
# Fails, writing nothing, if a language lacks a key English has or has one
# English does not, or if a translation drops a {0} placeholder.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$table = Get-Content (Join-Path $PSScriptRoot 'strings.json') -Raw -Encoding UTF8 | ConvertFrom-Json

$english = $table.'en-US'
$keys = $english.PSObject.Properties.Name

$problems = @()
foreach ($language in $table.PSObject.Properties) {
    $names = $language.Value.PSObject.Properties.Name
    foreach ($key in $keys) {
        if ($names -notcontains $key) { $problems += "$($language.Name): missing $key"; continue }
        $placeholders = [regex]::Matches($english.$key, '\{\d\}') | ForEach-Object Value
        foreach ($p in $placeholders) {
            if (-not $language.Value.$key.Contains($p)) { $problems += "$($language.Name): $key lacks $p" }
        }
    }
    foreach ($name in $names) {
        if ($keys -notcontains $name) { $problems += "$($language.Name): unknown key $name" }
    }
}
if ($problems) { throw ($problems -join "`n") }

$header = @'
<?xml version="1.0" encoding="utf-8"?>
<!-- Generated from tools\strings.json by tools\Generate-Strings.ps1: edit that, not this. -->
<root>
  <xsd:schema id="root" xmlns="" xmlns:xsd="http://www.w3.org/2001/XMLSchema" xmlns:msdata="urn:schemas-microsoft-com:xml-msdata">
    <xsd:import namespace="http://www.w3.org/XML/1998/namespace" />
    <xsd:element name="root" msdata:IsDataSet="true">
      <xsd:complexType>
        <xsd:choice maxOccurs="unbounded">
          <xsd:element name="data">
            <xsd:complexType>
              <xsd:sequence>
                <xsd:element name="value" type="xsd:string" minOccurs="0" msdata:Ordinal="1" />
                <xsd:element name="comment" type="xsd:string" minOccurs="0" msdata:Ordinal="2" />
              </xsd:sequence>
              <xsd:attribute name="name" type="xsd:string" use="required" msdata:Ordinal="1" />
              <xsd:attribute name="type" type="xsd:string" msdata:Ordinal="3" />
              <xsd:attribute name="mimetype" type="xsd:string" msdata:Ordinal="4" />
              <xsd:attribute ref="xml:space" />
            </xsd:complexType>
          </xsd:element>
        </xsd:choice>
      </xsd:complexType>
    </xsd:element>
  </xsd:schema>
  <resheader name="resmimetype">
    <value>text/microsoft-resx</value>
  </resheader>
  <resheader name="version">
    <value>2.0</value>
  </resheader>
  <resheader name="reader">
    <value>System.Resources.ResXResourceReader, System.Windows.Forms, Version=4.0.0.0, Culture=neutral, PublicKeyToken=b77a5c561934e089</value>
  </resheader>
  <resheader name="writer">
    <value>System.Resources.ResXResourceWriter, System.Windows.Forms, Version=4.0.0.0, Culture=neutral, PublicKeyToken=b77a5c561934e089</value>
  </resheader>
'@

$utf8 = New-Object System.Text.UTF8Encoding $false
foreach ($language in $table.PSObject.Properties) {
    $lines = @($header)
    foreach ($key in $keys) {
        $name = [System.Security.SecurityElement]::Escape($key)
        $value = [System.Security.SecurityElement]::Escape($language.Value.$key)
        $lines += "  <data name=`"$name`" xml:space=`"preserve`">"
        $lines += "    <value>$value</value>"
        $lines += '  </data>'
    }
    $lines += '</root>'

    $folder = Join-Path $root "src\FileSize\Strings\$($language.Name)"
    New-Item -ItemType Directory -Force $folder | Out-Null
    [System.IO.File]::WriteAllText((Join-Path $folder 'Resources.resw'), ($lines -join "`r`n") + "`r`n", $utf8)
}

# Explorer's "Open in File Size" is not drawn by the app, so its text goes
# where the menu's own code reads it: a table for the Store package's command
# (src\FileSize.Shell) and custom messages for the installer's registry entry.
$header = @(
    '// Generated from tools\strings.json by tools\Generate-Strings.ps1: edit that, not this.'
    '#pragma once'
    ''
    'namespace FileSize::Shell'
    '{'
    '    struct MenuTitle'
    '    {'
    '        wchar_t const* Language;'
    '        wchar_t const* Text;'
    '    };'
    ''
    '    /// "Open in File Size" in each of the app''s languages, English first.'
    '    inline constexpr MenuTitle MenuTitles[] = {'
)
foreach ($language in $table.PSObject.Properties) {
    $text = $language.Value.OpenInFileSize.Replace('\', '\\').Replace('"', '\"')
    $header += "        { L`"$($language.Name)`", L`"$text`" },"
}
$header += '    };'
$header += '}'
[System.IO.File]::WriteAllText((Join-Path $root 'src\FileSize.Shell\MenuTitles.h'), ($header -join "`r`n") + "`r`n", $utf8)

$messages = @(
    '; Generated from tools\strings.json by tools\Generate-Strings.ps1: edit that, not this.'
    '[CustomMessages]'
)
foreach ($language in $table.PSObject.Properties) {
    # Inno's language names (FileSize.iss [Languages]): en, ptBR, zhHans...
    $name = if ($language.Name -eq 'en-US') { 'en' } else { $language.Name.Replace('-', '') }
    $messages += "$name.OpenInFileSize=$($language.Value.OpenInFileSize)"
}
[System.IO.File]::WriteAllText((Join-Path $root 'installer\MenuTitles.iss'), ($messages -join "`r`n") + "`r`n",
    (New-Object System.Text.UTF8Encoding $true))

"Wrote $($table.PSObject.Properties.Name.Count) languages, $($keys.Count) strings each."
