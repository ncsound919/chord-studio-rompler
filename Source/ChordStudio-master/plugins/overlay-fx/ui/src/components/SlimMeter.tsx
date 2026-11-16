import { cn } from "../lib/utils";

export function SlimMeter({
  value, peak, tint, fromTop = false,
}: {
  value: number;
  peak: number;
  tint: string;
  fromTop?: boolean;
}) {
  const v = Math.max(0, Math.min(1, value));
  const pk = Math.max(0, Math.min(1, peak));
  return (
    <div className="relative h-full w-1.5 overflow-hidden rounded-full bg-black/45 ring-1 ring-white/5">
      <div
        className={cn("absolute w-full rounded-full transition-[height] duration-75", fromTop ? "top-0" : "bottom-0")}
        style={{ height: `${v * 100}%`, background: tint }}
      />
      <div className="absolute w-full bg-white/90" style={{ height: 1.5, [fromTop ? "top" : "bottom"]: `${pk * 100}%` }} />
    </div>
  );
}
