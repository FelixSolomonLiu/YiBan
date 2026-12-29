Add-Type -AssemblyName System.Speech
$s=New-Object System.Speech.Synthesis.SpeechSynthesizer
$s.SelectVoice('Microsoft David Desktop')
$s.Rate=0
$af=New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000,[System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen,[System.Speech.AudioFormat.AudioChannel]::Mono)
$scriptText=@('Welcome to the show. Today we are going to talk about the future of technology.', 'The meeting will start at nine tomorrow morning.', 'You can watch this video without an internet connection.', 'I would like to book a table for two people.', 'Good morning, everyone. It is a beautiful day in London.', 'If you have any questions, please let me know.', 'The new library opens next week. You can borrow books for free and read them at home.')
for($i=0;$i -lt $scriptText.Length;$i++){
$s.SetOutputToWaveFile((Join-Path $PSScriptRoot "voice$i.wav"),$af)
$s.Speak($scriptText[$i])
$s.SetOutputToNull()
}
$s.Dispose()
