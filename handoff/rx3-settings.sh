# The choices made on the SETTINGS screen (settings-ui.h). Sourced by rx3-env.sh on the Pi and by pc/run.sh, so plain sh.
#   rx3_load_settings FILE
# The file is read, never run: only the names and values below are taken, so a damaged line costs that one setting and
# the player still starts.
rx3_load_settings(){
  [ -f "$1" ] || return 0
  while IFS='=' read -r rx3_k rx3_v || [ -n "$rx3_k" ]; do
    case "$rx3_k=$rx3_v" in
      RX3_TEMPO_WHOLE_BPM=[01]|RX3_RMX=[01]|RX3_USB_WRITE=[01]) ;;
      RX3_QUANTIZE=off|RX3_QUANTIZE=on|RX3_QUANTIZE=firmware) ;;
      RX3_JOG_SCALE=|RX3_JOG_SCALE=[0-9].[0-9]|RX3_JOG_SCALE=[0-9].[0-9][0-9]) ;;
      RX3_JOG_DEADZONE=[0-9]|RX3_JOG_DEADZONE=[0-9][0-9]) ;;
      RX3_XFADER_CURVE=[123]) ;;
      RX3_FILTER=|RX3_FILTER=area-sharp|RX3_FILTER=area|RX3_FILTER=nearest) ;;
      *) continue;;
    esac
    export "$rx3_k=$rx3_v"
  done < "$1"
  unset rx3_k rx3_v
}
