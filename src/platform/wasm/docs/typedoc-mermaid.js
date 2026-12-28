const mermaidBlocks = [...document.querySelectorAll("pre > code.mermaid")];
const mermaidScript = document.currentScript;

async function renderMermaid() {
  const { default: mermaid } = await import(
    new URL("mermaid/mermaid.esm.min.mjs", mermaidScript.src).href
  );

  mermaid.initialize({ startOnLoad: false });

  const wrappers = [];
  const diagrams = mermaidBlocks.flatMap((block) => {
    const wrapper = document.createElement("div");
    wrapper.className = "mermaid-block";
    wrappers.push(wrapper);

    const variants = [
      ["light", "default"],
      ["dark", "dark"],
    ].map(([variant, theme]) => {
      const diagram = document.createElement("div");
      diagram.className = `mermaid ${variant}`;
      diagram.textContent = `%%{init: {"theme": "${theme}"}}%%\n${block.textContent}`;
      wrapper.append(diagram);
      return diagram;
    });

    wrapper.append(block.parentElement.cloneNode(true));
    block.parentElement.replaceWith(wrapper);
    return variants;
  });

  await mermaid.run({ nodes: diagrams });
  diagrams
    .filter((diagram) => diagram.classList.contains("dark"))
    .forEach((diagram) => {
      diagram.querySelectorAll(".flowchart-link").forEach((edge) => {
        edge.style.stroke = "#8b949e";
      });
      diagram.querySelectorAll("marker path").forEach((marker) => {
        marker.style.fill = "#8b949e";
      });
    });
  wrappers.forEach((wrapper) => wrapper.classList.add("rendered"));
}

if (mermaidBlocks.length > 0) {
  void renderMermaid();
}
