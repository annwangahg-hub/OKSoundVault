use std::collections::VecDeque;

// Worker-local LRU. Values are Arc handles to immutable peak pyramids.
pub(super) struct Recent<K,V> {
    entries: VecDeque<(K,V,usize)>,
    slots: usize,
    budget: usize,
}
impl<K: Eq,V: Clone> Recent<K,V> {
    pub(super) fn new(slots: usize, budget: usize) -> Self {
        Self {entries: VecDeque::new(),slots,budget}
    }
    pub(super) fn clear(&mut self) { self.entries.clear(); }
    pub(super) fn is_empty(&self) -> bool {self.entries.is_empty()}
    pub(super) fn get(&mut self,key:&K) -> Option<V> {
        let i=self.entries.iter().position(|v| &v.0==key)?;
        let item=self.entries.remove(i)?;
        let result=item.1.clone();
        self.entries.push_front(item);
        Some(result)
    }
    pub(super) fn insert(&mut self,key:K,value:V,bytes:usize) {
        self.entries.retain(|v|v.0!=key);
        if bytes>self.budget || self.slots==0 {return}
        while self.entries.len()>=self.slots || self.entries.iter().map(|v|v.2).sum::<usize>()>self.budget-bytes {
            self.entries.pop_back();
        }
        self.entries.push_front((key,value,bytes));
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn revisit_and_evict() {
        let mut c=Recent::new(2,10);
        c.insert(("a",1),1,4);
        c.insert(("b",1),2,4);
        assert_eq!(c.get(&("a",1)),Some(1));
        assert_eq!(c.get(&("a",2)),None);
        c.insert(("c",1),3,4);
        assert_eq!(c.get(&("b",1)),None);
        c.insert(("d",1),4,9);
        assert_eq!(c.entries.len(),1);
        c.insert(("d",1),5,11);
        assert!(c.is_empty());
        c.insert(("d",2),6,1);
        c.clear();
        assert!(c.is_empty());
    }
}
