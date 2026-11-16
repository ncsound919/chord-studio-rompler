/**
 * Turns whatever a rejected native call threw into something worth showing a
 * user. Bridge failures used to be invisible: the promise was dropped with
 * `void`, so a failed export or a dead backend looked exactly like nothing
 * happening.
 */
export function describeError(error: unknown): string {
  if (error instanceof Error && error.message) return error.message;
  if (typeof error === "string" && error) return error;
  return "Something went wrong talking to the audio engine.";
}
