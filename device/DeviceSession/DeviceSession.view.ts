export const title = "Open, stop and reopen an audio endpoint"

export function state(v: { state: string; callback: boolean }) {
  const label = {
    Closed: "No device session",
    Prepared: "Session ready to start",
    Running: "Device transfers audio",
    Lost: "Session needs close or recovery",
    Joining: "Waiting for the device to stop",
  }[v.state] ?? v.state
  return v.callback ? label + ", callback holds frames" : label
}

export function step(action: string) {
  return {
    Open: "Open a selected endpoint", Start: "Start callbacks",
    Enter: "Callback begins", Exit: "Callback releases frames",
    Interrupt: "Device stops unexpectedly", Close: "Request close",
    Joined: "Release buffers", CloseError: "Keep buffers for retry",
    Idle: null,
  }[action] ?? null
}
