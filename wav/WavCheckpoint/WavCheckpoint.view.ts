export const title = "Recover a WAV checkpoint"

export function state(v: { step: string }) {
    return {
      Writing: "Accept audio into scratch",
      SyncedScratch: "Checkpoint audio and header are synced",
      Renamed: "Reader can open the new WAV",
      DirectorySynced: "Destination entry is synced",
      Recovered: "Reader opens a valid checkpoint",
    }[v.step] ?? v.step
}

export function step(action: string) {
    return {
      Append: null,
      Seal: "Sync the complete checkpoint",
      Publish: "Replace the destination in one step",
      SyncDirectory: "Sync the containing directory",
      Acknowledge: "Report checkpoint success",
      Crash: "Lose power or stop the writer",
      ReadRecovered: null,
    }[action] ?? null
}
