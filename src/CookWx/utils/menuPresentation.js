'use strict'

function filter(recipes, categories, keyword, selectedMap) {
  const key = String(keyword || '').trim()
  const sections = categories.map((name, index) => ({ name, id: 'menu-section-' + index, recipes: [] }))
  const groups = new Map(sections.map(section => [section.name, section]))
  const items = []
  recipes.forEach(recipe => {
    if (key && ![recipe.title, recipe.subtitle, recipe.category].some(text => String(text || '').includes(key))) return
    const row = Object.assign({}, recipe, { selected: !!selectedMap[recipe.id] })
    items.push(row)
    const section = groups.get(row.category)
    if (section) section.recipes.push(row)
  })
  return { filteredRecipes: items, menuSections: sections }
}

function selectionPatch(data, selectedMap) {
  const patch = {}
  const collect = (rows, prefix) => rows.forEach((row, index) => {
    const selected = !!selectedMap[row.id]
    if (!!row.selected !== selected) patch[prefix + '[' + index + '].selected'] = selected
  })
  collect(data.recipes || [], 'recipes')
  collect(data.filteredRecipes || [], 'filteredRecipes')
  ;(data.menuSections || []).forEach((section, index) => collect(section.recipes, 'menuSections[' + index + '].recipes'))
  return patch
}

module.exports = { filter, selectionPatch }