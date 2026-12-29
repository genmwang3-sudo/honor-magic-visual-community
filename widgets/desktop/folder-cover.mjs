// One visible cell is reserved for opening the folder. Under capacity it is
// the add affordance; at capacity or above it previews the remaining items.
export const folderLayouts = [
  {columns:2,rows:2,coverLayout:null,label:'2行 × 2列'},
  {columns:2,rows:2,coverLayout:'grid-3x3',label:'2行 × 2列（9 图标位）'},
  {columns:2,rows:2,coverLayout:'app-drawer',label:'应用抽屉（2行 × 2列）'},
  {columns:2,rows:1,coverLayout:'row-3',label:'1行 × 2列（3 图标位）'},
  {columns:4,rows:2,coverLayout:null,label:'2行 × 4列'},
  {columns:4,rows:4,coverLayout:null,label:'4行 × 4列'}
];
export function folderCoverGrid(columns,rows,layout=null) {
  if(columns===2&&rows===2&&layout==='grid-3x3')return {columns:3,rows:3};
  if(columns===2&&rows===1)return {columns:3,rows:1};
  return {columns,rows};
}
export function folderCover(items, columns, rows, layout=null) {
  // A drawer has no reserved preview/add cell; it displays the same members
  // through a bounded scrolling viewport instead of changing their data.
  if(columns===2&&rows===2&&layout==='app-drawer')return {direct:items,empty:0,preview:[],plus:false,overflow:0,drawer:true};
  ({columns,rows}=folderCoverGrid(columns,rows,layout));
  const capacity = columns * rows, directCount = capacity - 1;
  return { direct: items.slice(0, directCount), empty: Math.max(0, directCount - items.length),
    preview: items.slice(directCount, directCount + 4), plus: items.length < capacity,
    overflow: Math.max(0, items.length - directCount - 4) };
}
