import { z } from 'zod';
const text = z.string().min(1);
const strings = z.array(text);
export const FeatureSchema = z.object({
  id: text,
  label: text,
  summary: text,
  color: text,
  files: strings,
  order: z.number(),
});
export const FunctionSchema = z.object({
  id: text,
  name: text,
  file: text,
  featureId: text,
  tags: strings,
  line: z.number().int().positive(),
  bodyStart: z.number().int().positive(),
  bodyEnd: z.number().int().positive(),
  static: z.boolean(),
  signature: text,
  returns: z.string(),
  params: z.array(z.object({ type: z.string(), name: z.string() })),
  aliases: strings,
  isDeclared: z.boolean(),
  recursive: z.boolean(),
  sccId: z.string().optional(),
  indirectCalls: z.array(z.object({ expression: text, line: z.number(), candidates: strings })),
  unresolved: strings,
  sourceComment: z.string(),
  bodyHash: text,
  sigHash: text,
  doxygenUrl: text,
  githubUrl: text,
  callGraphUrl: z.string().optional(),
  callerGraphUrl: z.string().optional(),
});
export const EdgeSchema = z.object({
  from: text,
  to: text,
  kind: z.enum(['call', 'ref', 'indirect-candidate']),
  count: z.number().int().positive(),
  line: z.number().int().positive(),
});
export const FileSchema = z.object({
  id: text,
  path: text,
  kind: z.enum(['c', 'h']),
  lines: z.number(),
  featureId: text,
  inBuild: z.boolean(),
  functions: strings,
  includes: strings,
  sourceUrl: text,
  doxygenUrl: z.string(),
  githubUrl: text,
});
export const GraphSchema = z.object({
  features: z.array(FeatureSchema),
  files: z.array(FileSchema),
  functions: z.array(FunctionSchema),
  edges: z.array(EdgeSchema),
  externals: z.array(z.object({ id: text, name: text, library: text, label: text })),
  sccs: z.array(z.object({ id: text, members: strings })),
});
export const DescriptionSchema = z.object({
  id: text,
  aliases: strings.optional(),
  summary: text,
  detail: z.string().optional(),
  inputs: strings.optional(),
  outputs: strings.optional(),
  notes: strings.optional(),
  links: z
    .array(
      z.object({
        label: text,
        href: text.refine(
          (v) => /^(https:\/\/|docs\/)/.test(v),
          'https URL または docs/ パスが必要です',
        ),
      }),
    )
    .optional(),
  status: z.enum(['draft', 'reviewed']),
  verified: z.object({
    bodyHash: text,
    sigHash: text,
    atCommit: text,
    calls: strings.optional(),
    notCalls: strings.optional(),
  }),
});
export const FlowSchema = z.object({
  id: text,
  title: text,
  scope: z.enum(['overview', 'feature', 'pipeline']),
  notes: z.string().optional(),
  nodes: z.array(
    z.object({
      id: text,
      label: text,
      summary: text,
      refs: strings,
      drillTo: z
        .object({ type: z.enum(['feature', 'file', 'function', 'flow']), id: text })
        .optional(),
      kind: z.enum(['step', 'decision', 'loop', 'io']).optional(),
      group: z.string().optional(),
    }),
  ),
  edges: z.array(
    z.object({
      from: text,
      to: text,
      label: z.string().optional(),
      skipCheck: z.string().min(1).optional(),
    }),
  ),
});
const Match = z
  .object({ path: z.string().optional(), fn: z.string().optional() })
  .refine((v) => !!v.path !== !!v.fn, 'path または fn を一つ指定してください');
export const FeatureConfigSchema = z.object({
  features: z.array(
    z.object({ id: text, label: text, summary: text, color: text, match: z.array(Match) }),
  ),
  tags: z.array(z.object({ id: text, label: text, match: z.array(Match) })),
});
export const ExternalConfigSchema = z.array(
  z.object({ id: text, label: text, match: strings, exclude: strings.optional() }),
);
export type Graph = z.infer<typeof GraphSchema>;
export type FunctionNode = z.infer<typeof FunctionSchema>;
export type FileNode = z.infer<typeof FileSchema>;
export type Feature = z.infer<typeof FeatureSchema>;
export type Edge = z.infer<typeof EdgeSchema>;
export type Flow = z.infer<typeof FlowSchema> & { warnings?: string[] };
export type Description = z.infer<typeof DescriptionSchema> & {
  state?: 'ok' | 'stale' | 'claim-violated' | 'orphan';
  staleReasons?: string[];
};
export type Issue = { code: string; id: string; message: string; severity: 'warning' | 'error' };
export type Report = {
  issues: Issue[];
  stats: {
    described: number;
    missing: number;
    stale: number;
    claims: number;
    orphans: number;
    draft: number;
    coverage: number;
  };
  publishable: boolean;
};
export type Meta = {
  schemaVersion: 1;
  repo: { url: string; owner: string; name: string };
  commit: {
    sha: string;
    short: string;
    branch: string;
    date: string;
    subject: string;
    dirty: boolean;
  };
  generatedAt: string;
  tools: { doxygen: string; graphviz: string; node: string; analyzer: string };
  stats: Report['stats'] & { files: number; functions: number; edges: number };
  doxygenWarnings: number;
  limitations: string[];
  archify: { url: string; revision: string; stale: boolean }[];
};
export type SearchEntry = {
  id: string;
  type: 'function' | 'file' | 'feature';
  label: string;
  summary: string;
  text: string;
};
export type Source = { path: string; sha: string; lines: string[] };
export type Dataset = {
  graph: Graph;
  flows: Flow[];
  content: Description[];
  meta: Meta;
  report: Report;
  search: SearchEntry[];
};
