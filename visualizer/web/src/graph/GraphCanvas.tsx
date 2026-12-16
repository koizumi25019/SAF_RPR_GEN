import { useEffect, useMemo, useRef, useState } from 'react';
import {
  ReactFlow,
  ReactFlowProvider,
  Background,
  Controls,
  MiniMap,
  Handle,
  Position,
  useReactFlow,
  useNodesState,
  useNodesInitialized,
  useUpdateNodeInternals,
  ViewportPortal,
  MarkerType,
  type NodeProps,
  type Node,
  type Edge,
} from '@xyflow/react';
import dagre from '@dagrejs/dagre';
import type { View, VisualNode } from './views.ts';
type CardData = VisualNode & {
  handleSource: Position;
  handleTarget: Position;
  onSelect: (node: VisualNode) => void;
  onExpand: (id: string) => void;
  onCenter: (id: string) => void;
  expanded: boolean;
  onInfo: (node: VisualNode) => void;
};
type CardNode = Node<CardData, 'card'>;
function Card({ id, data, selected }: NodeProps<CardNode>) {
  const d = data;
  const updateNodeInternals = useUpdateNodeInternals();
  useEffect(() => {
    updateNodeInternals(id);
  }, [id, d.handleSource, d.handleTarget]);
  return (
    <div
      className={`graph-card ${d.kind} ${selected ? 'selected' : ''} ${d.state && d.state !== 'ok' ? 'needs-review' : ''}`}
    >
      <Handle type="target" position={d.handleTarget} isConnectable={false} />
      <div className="node-meta">
        <span>{d.badge || d.kind}</span>
        <button
          className="node-info nodrag"
          aria-label={`${d.label}の説明`}
          onClick={() => d.onInfo(d)}
        >
          <span aria-hidden="true">i</span>
        </button>
      </div>
      <button
        className="node-main nodrag"
        onClick={() => d.onSelect(d)}
        aria-label={`${d.kind === 'concept' ? '概念' : d.fn ? '関数' : ''} ${d.label} ${d.summary}`}
      >
        <strong>{d.label}</strong>
        <span>{d.summary}</span>
      </button>
      {d.fn ? (
        <div className="node-actions">
          <button
            className="nodrag"
            onClick={() => d.onExpand(d.id)}
            aria-label={`${d.label}の${d.expanded ? '折りたたみ' : '展開'}`}
          >
            {d.expanded ? '− 折りたたむ' : '＋ 展開'}
          </button>
          <button
            className="nodrag"
            onClick={() => d.onCenter(d.id)}
            aria-label={`${d.label}を中心にする`}
          >
            中心にする ↗
          </button>
        </div>
      ) : (
        d.target && (
          <div className="node-hint">
            探索する <span>↗</span>
          </div>
        )
      )}
      <Handle type="source" position={d.handleSource} isConnectable={false} />
    </div>
  );
}
const nodeTypes = { card: Card };
function Canvas(props: Props) {
  const { view, mobile, selected } = props;
  const rf = useReactFlow<CardNode>();
  const initialized = useNodesInitialized();
  const rootElement = useRef<HTMLDivElement>(null);
  const [wideOverview, setWideOverview] = useState(false);
  useEffect(() => {
    if (!rootElement.current) return;
    const observer = new ResizeObserver((entries) => {
      const { width, height } = entries[0].contentRect;
      setWideOverview(width / Math.max(height, 1) > 1.65);
    });
    observer.observe(rootElement.current);
    return () => observer.disconnect();
  }, []);
  const anchor = useRef<{ id: string; x: number; y: number } | null>(null);
  const model = useMemo(() => {
    const layout = new dagre.graphlib.Graph();
    layout.setGraph({
      rankdir: mobile ? 'TB' : 'LR',
      nodesep: 30,
      ranksep: 95,
      marginx: 30,
      marginy: 30,
    });
    layout.setDefaultEdgeLabel(() => ({}));
    view.nodes.forEach((n) =>
      layout.setNode(n.id, { width: 268, height: n.fn ? (mobile ? 200 : 174) : 158 }),
    );
    view.edges.forEach((e) => layout.setEdge(e.from, e.to));
    dagre.layout(layout);
    const overview = props.overview && !mobile;
    const nodes: CardNode[] = view.nodes.map((node, i) => {
      const p = layout.node(node.id);
      // A readable six-step overview that follows a two-column reading path.
      const row = wideOverview ? (i < 3 ? 0 : 1) : Math.floor(i / 2),
        column = wideOverview ? (i < 3 ? i : 5 - i) : row % 2 ? 1 - (i % 2) : i % 2;
      return {
        id: node.id,
        type: 'card',
        ariaRole: 'group',
        focusable: false,
        selected: selected === node.id,
        position: overview
          ? { x: column * 355, y: row * (wideOverview ? 255 : 220) }
          : { x: p.x - 134, y: p.y - (node.fn ? 87 : 79) },
        data: {
          ...node,
          handleSource: mobile
            ? Position.Bottom
            : overview && (wideOverview ? i === 2 : i % 2 === 1 && i < 5)
              ? Position.Bottom
              : overview && row % 2 === 1
                ? Position.Left
                : Position.Right,
          handleTarget: mobile
            ? Position.Top
            : overview && (wideOverview ? i === 3 : i % 2 === 0 && i > 0)
              ? Position.Top
              : overview && row % 2 === 1
                ? Position.Right
                : Position.Left,
          expanded: props.expanded.includes(node.id),
          onSelect: props.onSelect,
          onExpand: (id: string) => {
            const prior = rf.getNode(id);
            if (prior) anchor.current = { id, ...prior.position };
            props.onExpand(id);
          },
          onCenter: props.onCenter,
          onInfo: props.onInfo,
        },
      };
    });
    const edges: Edge[] = view.edges.map((e, i) => ({
      id: `${e.from}-${e.to}-${i}`,
      source: e.from,
      target: e.to,
      type: 'smoothstep',
      label: e.label || (e.count && e.count > 1 ? `${e.count}` : undefined),
      animated: false,
      markerEnd: {
        type: MarkerType.ArrowClosed,
        width: 16,
        height: 16,
        color: e.kind === 'concept' ? '#387a7e' : '#7e8b99',
      },
      style: {
        stroke: e.kind === 'concept' ? '#387a7e' : '#7e8b99',
        strokeWidth: e.kind === 'concept' ? 2 : 1.2,
        strokeDasharray:
          e.kind === 'ref' ? '2 5' : e.kind === 'indirect-candidate' ? '7 5' : undefined,
      },
      labelStyle: { fill: 'var(--text)', fontSize: 12 },
      labelBgStyle: { fill: 'var(--surface)' },
    }));
    return { nodes, edges };
  }, [
    view,
    selected,
    props.expanded,
    props.onSelect,
    props.onExpand,
    props.onCenter,
    props.onInfo,
    props.overview,
    mobile,
    wideOverview,
  ]);
  const [nodes, setNodes, onNodesChange] = useNodesState<CardNode>(model.nodes);
  useEffect(() => {
    setNodes((previous) =>
      model.nodes.map((node) => ({
        ...node,
        measured: previous.find((n) => n.id === node.id)?.measured,
      })),
    );
  }, [model, setNodes]);
  const signature = view.nodes.map((n) => n.id).join('|');
  useEffect(() => {
    if (!initialized || rf.getNodes().length !== model.nodes.length) return;
    const frame = requestAnimationFrame(() => {
      if (anchor.current && model.nodes.some((n) => n.id === anchor.current!.id)) {
        const current = model.nodes.find((n) => n.id === anchor.current!.id)!;
        const viewport = rf.getViewport();
        rf.setViewport({
          ...viewport,
          x: viewport.x + (anchor.current.x - current.position.x) * viewport.zoom,
          y: viewport.y + (anchor.current.y - current.position.y) * viewport.zoom,
        });
        anchor.current = null;
      } else if (mobile && model.nodes.length > 3) {
        const start = model.nodes.find((n) => n.id === selected) || model.nodes[0];
        if (start)
          rf.setCenter(
            start.position.x + 134,
            start.position.y + (rootElement.current?.clientHeight || 400) / 2 - 20,
            { zoom: 1 },
          );
      } else rf.fitView({ padding: '6%', maxZoom: 1 });
    });
    return () => cancelAnimationFrame(frame);
    // Only reframe when topology or viewport class changes, not on selection or tab clicks.
  }, [signature, mobile, initialized, nodes.length, wideOverview]);
  const cyclicGroups = [
    ...new Set(model.nodes.map((n) => n.data.fn?.sccId).filter((id): id is string => !!id)),
  ].map((id) => {
    const members = model.nodes.filter((n) => n.data.fn?.sccId === id);
    const x = Math.min(...members.map((n) => n.position.x)) - 15,
      y = Math.min(...members.map((n) => n.position.y)) - 25;
    return {
      id,
      x,
      y,
      width: Math.max(...members.map((n) => n.position.x + 268)) - x + 15,
      height: Math.max(...members.map((n) => n.position.y + (mobile ? 200 : 174))) - y + 15,
    };
  });
  return (
    <ReactFlow<CardNode>
      ref={rootElement}
      nodes={nodes}
      onNodesChange={onNodesChange}
      edges={model.edges}
      nodeTypes={nodeTypes}
      nodesDraggable={false}
      nodesConnectable={false}
      edgesFocusable={false}
      onlyRenderVisibleElements={initialized}
      minZoom={0.15}
      maxZoom={1.8}
      panOnScroll
      zoomOnDoubleClick={false}
      onNodeDoubleClick={(event, node) => {
        if ((event.target as HTMLElement).closest('.node-main') && node.data.fn)
          props.onCenter(node.id);
      }}
      deleteKeyCode={null}
      aria-label="コード探索グラフ"
      ariaLabelConfig={{
        'controls.zoomIn.ariaLabel': '拡大',
        'controls.zoomOut.ariaLabel': '縮小',
        'controls.fitView.ariaLabel': '全体を表示',
        'minimap.ariaLabel': 'グラフのミニマップ',
      }}
    >
      <ViewportPortal>
        {cyclicGroups.map((g) => (
          <div
            key={g.id}
            className="scc-frame"
            style={{ transform: `translate(${g.x}px, ${g.y}px)`, width: g.width, height: g.height }}
          >
            <span>↔ 循環・強連結成分</span>
          </div>
        ))}
      </ViewportPortal>
      <Background gap={22} size={1} color="var(--dot)" />
      <Controls position={mobile ? 'bottom-right' : 'bottom-left'} showInteractive={false} />
      {!mobile && (
        <MiniMap pannable zoomable nodeColor={() => '#91aaa8'} maskColor="var(--minimap-mask)" />
      )}
    </ReactFlow>
  );
}
type Props = {
  view: View;
  mobile: boolean;
  selected: string;
  expanded: string[];
  overview: boolean;
  onSelect: (node: VisualNode) => void;
  onExpand: (id: string) => void;
  onCenter: (id: string) => void;
  onInfo: (node: VisualNode) => void;
};
export default function GraphCanvas(props: Props) {
  return (
    <ReactFlowProvider>
      <Canvas {...props} />
    </ReactFlowProvider>
  );
}
