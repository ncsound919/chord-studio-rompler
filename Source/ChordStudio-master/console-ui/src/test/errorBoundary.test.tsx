import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { ErrorBoundary } from "../ErrorBoundary";
import { PluginFrame } from "../panels/PluginFrame";

afterEach(() => {
  cleanup();
  vi.restoreAllMocks();
});

function Bomb({ armed }: { armed: boolean }) {
  if (armed) throw new Error("kaboom");
  return <span>fine</span>;
}

function ThrowValue({ value }: { value: unknown }): never {
  throw value;
}

describe("ErrorBoundary", () => {
  it("renders children when nothing throws", () => {
    render(<ErrorBoundary label="Region"><Bomb armed={false} /></ErrorBoundary>);
    expect(screen.getByText("fine")).toBeTruthy();
  });

  it("contains a render error, names the region and reports it once", () => {
    const onError = vi.fn();
    vi.spyOn(console, "error").mockImplementation(() => undefined);
    render(<ErrorBoundary label="Scope" onError={onError}><Bomb armed /></ErrorBoundary>);
    const alert = screen.getByRole("alert");
    expect(alert.textContent).toContain("Scope hit an error");
    expect(alert.textContent).toContain("kaboom");
    expect(onError).toHaveBeenCalledTimes(1);
  });

  it("contains null and safely stringifies non-Error thrown values", () => {
    vi.spyOn(console, "error").mockImplementation(() => undefined);
    const onError = vi.fn();
    const { unmount } = render(
      <ErrorBoundary label="Null" onError={onError}><ThrowValue value={null} /></ErrorBoundary>,
    );
    expect(screen.getByRole("alert").textContent).toContain("null");
    expect(onError).toHaveBeenCalledWith(null, expect.anything());
    unmount();

    render(
      <ErrorBoundary label="Object"><ThrowValue value={{ toString: () => { throw new Error("bad stringify"); } }} /></ErrorBoundary>,
    );
    expect(screen.getByRole("alert").textContent).toContain("Unknown error");
  });

  it("recovers through Try again once the cause is gone", () => {
    vi.spyOn(console, "error").mockImplementation(() => undefined);
    let armed = true;
    const Flaky = () => <Bomb armed={armed} />;
    render(<ErrorBoundary label="Region"><Flaky /></ErrorBoundary>);
    expect(screen.getByRole("alert")).toBeTruthy();
    armed = false;
    fireEvent.click(screen.getByRole("button", { name: "Try again" }));
    expect(screen.getByText("fine")).toBeTruthy();
    expect(screen.queryByRole("alert")).toBeNull();
  });

  it("clears itself when resetKeys change", () => {
    vi.spyOn(console, "error").mockImplementation(() => undefined);
    const { rerender } = render(<ErrorBoundary label="R" resetKeys={[1]}><Bomb armed /></ErrorBoundary>);
    expect(screen.getByRole("alert")).toBeTruthy();
    rerender(<ErrorBoundary label="R" resetKeys={[2]}><Bomb armed={false} /></ErrorBoundary>);
    expect(screen.getByText("fine")).toBeTruthy();
  });

  it("a crashing PluginFrame display leaves the controls usable", () => {
    vi.spyOn(console, "error").mockImplementation(() => undefined);
    render(<PluginFrame name="X" tag="T" subtitle="S" screen={<Bomb armed />}><button type="button">Control</button></PluginFrame>);
    expect(screen.getByRole("alert").textContent).toContain("X display hit an error");
    expect(screen.getByRole("button", { name: "Control" })).toBeTruthy();
  });

  it("resets PluginFrame boundaries when resetKeys change", () => {
    vi.spyOn(console, "error").mockImplementation(() => undefined);
    const { rerender } = render(
      <PluginFrame name="X" tag="T" subtitle="S" resetKeys={["eq"]} screen={<Bomb armed />}>
        <button type="button">Control</button>
      </PluginFrame>,
    );
    expect(screen.getByRole("alert").textContent).toContain("X display hit an error");

    rerender(
      <PluginFrame name="X" tag="T" subtitle="S" resetKeys={["dynamics"]} screen={<Bomb armed={false} />}>
        <button type="button">Control</button>
      </PluginFrame>,
    );
    expect(screen.getByText("fine")).toBeTruthy();
    expect(screen.queryByRole("alert")).toBeNull();
  });
});
