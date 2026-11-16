import { readFileSync } from "node:fs";

/**
 * Reads the output vocabulary dimension straight out of an ONNX file, with no
 * runtime dependency. `onnxruntime-web` can only be loaded in the WebView (it
 * needs WebAssembly + a real origin), so a unit test cannot ask it for model
 * metadata -- but the vocab size is a constant in the graph's output shape and
 * is cheap to read from the protobuf.
 *
 * This exists so `tokenToChord.test.ts` can assert that the hand-maintained
 * vocabulary still matches the model it ships with. That pairing is otherwise
 * invisible: swapping the .onnx file would silently shift START/END and corrupt
 * every next-chord prediction.
 *
 * Implements just enough protobuf/ONNX decoding for:
 *   ModelProto.graph (7) -> GraphProto.output (12) -> ValueInfoProto.type (2)
 *   -> TypeProto.tensor_type (1) -> TensorProto.shape (2)
 *   -> TensorShapeProto.dim (1) -> Dimension.dim_value (1)
 */
function readVarint(bytes: Uint8Array, start: number): [bigint, number] {
  let value = 0n;
  let shift = 0n;
  let index = start;

  while (index < bytes.length) {
    const byte = bytes[index++];
    value |= BigInt(byte & 0x7f) << shift;
    if ((byte & 0x80) === 0) return [value, index];
    shift += 7n;
  }

  return [value, index];
}

interface Field {
  number: number;
  bytes?: Uint8Array;
  value?: bigint;
}

function readFields(bytes: Uint8Array): Field[] {
  const fields: Field[] = [];
  let index = 0;

  while (index < bytes.length) {
    let key: bigint;
    [key, index] = readVarint(bytes, index);

    const fieldNumber = Number(key >> 3n);
    const wireType = Number(key & 7n);

    if (wireType === 0) {
      let value: bigint;
      [value, index] = readVarint(bytes, index);
      fields.push({ number: fieldNumber, value });
    } else if (wireType === 2) {
      let length: bigint;
      [length, index] = readVarint(bytes, index);
      const end = index + Number(length);
      fields.push({ number: fieldNumber, bytes: bytes.subarray(index, end) });
      index = end;
    } else if (wireType === 5) {
      index += 4;
    } else if (wireType === 1) {
      index += 8;
    } else {
      break; // Unknown/unsupported wire type: stop rather than misread.
    }
  }

  return fields;
}

/** The output shape of the file's first graph output, e.g. [1, 256, 1035]. */
export function readOnnxOutputShape(path: string): number[] {
  const model = readFields(new Uint8Array(readFileSync(path)));
  const graph = model.find((field) => field.number === 7);

  if (!graph?.bytes) throw new Error(`No graph in ONNX model: ${path}`);

  const output = readFields(graph.bytes).find((field) => field.number === 12);

  if (!output?.bytes) throw new Error(`No graph output in ONNX model: ${path}`);

  const valueInfo = readFields(output.bytes);
  const type = valueInfo.find((field) => field.number === 2);

  if (!type?.bytes) throw new Error(`No type on ONNX output: ${path}`);

  const tensorType = readFields(type.bytes).find((field) => field.number === 1);

  if (!tensorType?.bytes) throw new Error(`No tensor type on ONNX output: ${path}`);

  const shape = readFields(tensorType.bytes).find((field) => field.number === 2);

  if (!shape?.bytes) throw new Error(`No shape on ONNX output: ${path}`);

  const dims: number[] = [];

  for (const dim of readFields(shape.bytes)) {
    if (dim.number !== 1 || !dim.bytes) continue;
    const dimValue = readFields(dim.bytes).find((field) => field.number === 1);
    if (!dimValue) throw new Error(`Non-static ONNX output dimension: ${path}`);
    dims.push(Number(dimValue.value));
  }

  return dims;
}
