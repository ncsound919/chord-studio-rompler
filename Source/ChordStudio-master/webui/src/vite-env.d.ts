/// <reference types="vite/client" />

interface ImportMetaEnv {
  readonly VITE_RECOURSE_URL?: string;
  readonly VITE_RECOURSE_SECRET?: string;
}

interface ImportMeta {
  readonly env: ImportMetaEnv;
}
