import { describe, expect, it } from "vitest";
import { render, screen } from "@testing-library/react";
import { FitScale } from "./FitScale";

// jsdom reports clientWidth/clientHeight as 0, so these tests drive the two
// branches that matter: a container that cannot be measured (must not produce
// NaN or a zero scale, which would collapse the panel) and a clamp at each end.
function stubWidth(clientWidth: number) {
  Object.defineProperty(HTMLElement.prototype, "clientWidth", {
    configurable: true,
    get: () => clientWidth,
  });
}

describe("FitScale", () => {
  it("clamps to minScale, never 0 or NaN, when the container cannot be measured", () => {
    stubWidth(0);
    render(
      <FitScale width={1320} height={780}>
        <p>panel</p>
      </FitScale>,
    );

    // clientWidth 0 must not produce scale(0) or scale(NaN), which would
    // collapse the deck: Math.max(minScale, ...) floors it at minScale.
    const inner = screen.getByText("panel").parentElement as HTMLElement;
    expect(inner.style.transform).toBe("scale(0.85)");
    expect(inner.style.transform).not.toMatch(/NaN|0\)/);
  });

  it("does not shrink below minScale", () => {
    stubWidth(100);
    render(
      <FitScale width={1320} height={780} minScale={0.85}>
        <p>tiny</p>
      </FitScale>,
    );

    const inner = screen.getByText("tiny").parentElement as HTMLElement;
    expect(inner.style.transform).toBe("scale(0.85)");
  });

  it("does not grow past maxScale", () => {
    stubWidth(100000);
    render(
      <FitScale width={1320} height={780} maxScale={1.4}>
        <p>huge</p>
      </FitScale>,
    );

    const inner = screen.getByText("huge").parentElement as HTMLElement;
    expect(inner.style.transform).toBe("scale(1.4)");
  });

  it("scales to the container width when it fits between the clamps", () => {
    stubWidth(1320 / 2);   // exactly minScale
    const { rerender } = render(
      <FitScale width={1320} height={780} minScale={0.1} maxScale={1.4}>
        <p>half</p>
      </FitScale>,
    );

    const inner = screen.getByText("half").parentElement as HTMLElement;
    expect(inner.style.transform).toBe("scale(0.5)");

    // The sized wrapper must track the scale, or the scroll area is wrong.
    const box = inner.parentElement as HTMLElement;
    expect(box.style.width).toBe("660px");

    rerender(
      <FitScale width={1320} height={780} minScale={0.1} maxScale={2}>
        <p>half</p>
      </FitScale>,
    );
    expect((screen.getByText("half").parentElement as HTMLElement).style.transform).toBe("scale(0.5)");
  });
});